// vfx_house.c — the house effects (see vfx_house.h). Presentation only: libm allowed, nothing here is sim
// state, and the World is only read.
#include "vfx_house.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "sm_sim.h"

#define PARTS 3072
#define HIST 32                         // ticks of per-entity history (transitions across a rollback)

enum { TEX_SOFT, TEX_STAR, TEX_RING, TEX_BUBBLE, TEX_UBUB_FILL, TEX_UBUB_RIM, TEX_COUNT };
enum { SHAPE_BILLBOARD, SHAPE_STREAK, SHAPE_BEAM };

typedef struct Part {
    u8 live, tex, add, shape;
    u8 ztest;
    u8 _pad[3];
    u32 inst;                           // the instance that owns it (a cancel fades its particles)
    f32 p[3], v[3], dir[3];
    f32 age, life, size0, size1, len, grav, drag, rot, spin;
    u8 c0[4], c1[4];                    // colour at birth and at death (rgba)
} Part;

typedef struct Hist {
    u64 tick;
    bool set;
    u8 sit[SM_MAX_ENTITIES];
    u8 kind[SM_MAX_ENTITIES];
    s32 state[SM_MAX_ENTITIES];
    Vec3 pos[SM_MAX_ENTITIES];
    u16 kos[SM_MAX_PORTS];
} Hist;

struct VfxHouse {
    VfxHouseSetup setup;
    VfxGpu gpu;
    u32 tex[TEX_COUNT];
    Part p[PARTS];
    u32 cursor;
    u32 next_inst;
    Hist hist[HIST];
    VfxHouseStats st;
    u32 seed;                           // the particles' cosmetic randomness, reseeded per event
    const World *world;                 // the World on display (step/draw): the shield bubbles
    struct { u64 tick; f32 c[3], r; bool set; } ubub[SM_MAX_ENTITIES];   // Ultimate's bubble as last seen active (it lingers 3 ticks past the shield: a dodge starts inside it)
};

// --- randomness (cosmetic, per effect: the same event makes the same particles) ------------------------

static u32 rnd(VfxHouse *h)
{
    h->seed ^= h->seed << 13;
    h->seed ^= h->seed >> 17;
    h->seed ^= h->seed << 5;
    return h->seed;
}
static f32 rndf(VfxHouse *h) { return (f32)(rnd(h) & 0xFFFFFF) / 16777216.0F; }   // [0, 1)
static f32 rnds(VfxHouse *h) { return rndf(h) * 2.0F - 1.0F; }                      // [-1, 1)

// --- textures ---------------------------------------------------------------------------------------------

#define TS 64
static u32 make_tex(VfxHouse *h, int kind)
{
    if (!h->gpu.tex_create) return 0;
    u8 *px = malloc(TS * TS * 4);
    for (int y = 0; y < TS; y++)
        for (int x = 0; x < TS; x++) {
            f32 dx = ((f32)x + 0.5F) / (TS * 0.5F) - 1.0F, dy = ((f32)y + 0.5F) / (TS * 0.5F) - 1.0F;
            f32 r = sqrtf(dx * dx + dy * dy), a = 0.0F;
            switch (kind) {
            case TEX_SOFT: a = r < 1.0F ? expf(-4.0F * r * r) * (1.0F - r) : 0.0F; break;
            case TEX_STAR: {
                // a bright core and four long rays plus four short ones
                f32 ax = fabsf(dx), ay = fabsf(dy), d1 = fabsf(dx - dy) * 0.7071F, d2 = fabsf(dx + dy) * 0.7071F;
                f32 ray = expf(-60.0F * ay * ay) * (1.0F - ax) + expf(-60.0F * ax * ax) * (1.0F - ay);
                f32 ray2 = 0.5F * (expf(-80.0F * d1 * d1) + expf(-80.0F * d2 * d2)) * (1.0F - r);
                a = expf(-10.0F * r * r) + ray + ray2;
                if (r >= 1.0F) a = 0.0F;
                break;
            }
            case TEX_RING: a = r < 1.0F ? expf(-60.0F * (r - 0.8F) * (r - 0.8F)) : 0.0F; break;
            case TEX_BUBBLE: a = r < 1.0F ? 0.25F + 0.75F * powf(r, 6.0F) - (r > 0.97F ? (r - 0.97F) * 25.0F : 0.0F) : 0.0F; break;
            // Ultimate's bubble (claim ult.vfx.shield-bubble-look): a dark translucent fill and a thin bright rim
            case TEX_UBUB_FILL: a = r < 1.0F ? 0.4F * (r > 0.95F ? (1.0F - r) * 20.0F : 1.0F) : 0.0F; break;
            case TEX_UBUB_RIM: a = r < 0.985F ? powf(r, 12.0F) * 1.2F : (r < 1.0F ? (1.0F - r) * 66.0F : 0.0F); break;
            default: break;
            }
            a = a < 0.0F ? 0.0F : a > 1.0F ? 1.0F : a;
            u8 *p = px + 4 * (y * TS + x);
            p[0] = p[1] = p[2] = 255;
            p[3] = (u8)(a * 255.0F + 0.5F);
        }
    u32 t = h->gpu.tex_create(h->gpu.user, px, TS, TS, true);
    free(px);
    return t;
}

// --- particles --------------------------------------------------------------------------------------------

static Part *part_new(VfxHouse *h, u32 inst)
{
    // a free slot from the cursor on; when full, the oldest in that stretch goes
    Part *best = NULL;
    for (u32 k = 0; k < PARTS; k++) {
        Part *p = &h->p[(h->cursor + k) % PARTS];
        if (!p->live) {
            best = p;
            h->cursor = (h->cursor + k + 1) % PARTS;
            break;
        }
    }
    if (!best) {
        best = &h->p[h->cursor];
        h->cursor = (h->cursor + 1) % PARTS;
    }
    memset(best, 0, sizeof *best);
    best->live = 1;
    best->inst = inst;
    best->drag = 1.0F;
    h->st.particles++;
    return best;
}

static void rgba(u8 *o, const f32 *c, f32 a)
{
    for (int k = 0; k < 3; k++) {
        f32 v = c[k] < 0.0F ? 0.0F : c[k] > 1.0F ? 1.0F : c[k];
        o[k] = (u8)(v * 255.0F + 0.5F);
    }
    o[3] = (u8)((a < 0.0F ? 0.0F : a > 1.0F ? 1.0F : a) * 255.0F + 0.5F);
}

static void part_step(Part *p)
{
    if (!p->live) return;
    p->age += 1.0F;
    if (p->age >= p->life) {
        p->live = 0;
        return;
    }
    for (int k = 0; k < 3; k++) p->p[k] += p->v[k];
    for (int k = 0; k < 3; k++) p->v[k] *= p->drag;
    p->v[1] -= p->grav;
    p->rot += p->spin;
}

// --- the effects ---------------------------------------------------------------------------------------------

// Each element's colours: the flash's core, its rim, the sparks.
static const f32 kElem[VFXH_EL_COUNT][3][3] = {
    [VFXH_EL_NORMAL] = { { 1.0F, 0.95F, 0.7F }, { 1.0F, 0.55F, 0.1F }, { 1.0F, 0.85F, 0.35F } },
    [VFXH_EL_FIRE] = { { 1.0F, 0.85F, 0.4F }, { 1.0F, 0.3F, 0.02F }, { 1.0F, 0.45F, 0.05F } },
    [VFXH_EL_ELEC] = { { 0.95F, 1.0F, 1.0F }, { 0.3F, 0.7F, 1.0F }, { 1.0F, 1.0F, 0.4F } },
    [VFXH_EL_SLASH] = { { 1.0F, 1.0F, 1.0F }, { 0.45F, 0.65F, 1.0F }, { 0.8F, 0.9F, 1.0F } },
    [VFXH_EL_ICE] = { { 0.9F, 1.0F, 1.0F }, { 0.35F, 0.75F, 1.0F }, { 0.7F, 0.95F, 1.0F } },
    [VFXH_EL_DARK] = { { 0.95F, 0.7F, 1.0F }, { 0.45F, 0.05F, 0.6F }, { 0.7F, 0.2F, 0.9F } },
    [VFXH_EL_AURA] = { { 0.85F, 0.95F, 1.0F }, { 0.15F, 0.35F, 1.0F }, { 0.4F, 0.6F, 1.0F } },
    [VFXH_EL_WATER] = { { 0.85F, 0.95F, 1.0F }, { 0.2F, 0.5F, 0.95F }, { 0.6F, 0.8F, 1.0F } },
    [VFXH_EL_COIN] = { { 1.0F, 1.0F, 0.75F }, { 1.0F, 0.8F, 0.1F }, { 1.0F, 0.9F, 0.3F } },
};

static void flash(VfxHouse *h, u32 inst, Vec3 pos, int tex, f32 size, f32 grow, f32 life, const f32 *c0, const f32 *c1, f32 a0)
{
    Part *p = part_new(h, inst);
    p->tex = (u8)tex, p->add = 1, p->shape = SHAPE_BILLBOARD;
    p->p[0] = pos.x, p->p[1] = pos.y, p->p[2] = pos.z;
    p->life = life;
    p->size0 = size, p->size1 = size * grow;
    p->rot = rndf(h) * 6.2832F;
    rgba(p->c0, c0, a0);
    rgba(p->c1, c1, 0.0F);
}

// A hit spark: a star flash and a softer core in the element's colours, streaks flying out along the
// launch (or at random), more and bigger the stronger the hit; fire trails embers, electricity crackles,
// ice sheds shards.
static void spark(VfxHouse *h, u32 inst, Vec3 pos, u32 el, u32 strength, f32 ref, Vec2 dir)
{
    if (el >= VFXH_EL_COUNT) el = VFXH_EL_NORMAL;
    const f32(*c)[3] = kElem[el];
    f32 s = ref * (0.85F + 0.3F * (f32)strength);
    const f32 white[3] = { 1, 1, 1 };
    flash(h, inst, pos, TEX_STAR, s * 1.1F, 1.6F, 8.0F + (f32)strength, white, c[1], 1.0F);
    flash(h, inst, pos, TEX_SOFT, s * 0.9F, 1.3F, 6.0F + (f32)strength, c[0], c[1], 0.9F);
    if (strength >= 2) flash(h, inst, pos, TEX_RING, s * 0.5F, 3.0F, 9.0F, c[0], c[1], 0.8F);
    u32 n = 6 + 3 * strength + (el == VFXH_EL_ELEC ? 4 : 0);
    f32 dl = sqrtf(dir.x * dir.x + dir.y * dir.y);
    for (u32 i = 0; i < n; i++) {
        Part *p = part_new(h, inst);
        p->tex = TEX_SOFT, p->add = 1, p->shape = SHAPE_STREAK;
        f32 ang = rndf(h) * 6.2832F;
        f32 vx = cosf(ang), vy = sinf(ang), vz = rnds(h) * 0.3F;
        if (dl > 1e-3F && i % 3 != 0) {   // most follow the launch, in a 70-degree fan
            f32 a = atan2f(dir.y, dir.x) + rnds(h) * 0.6F;
            vx = cosf(a), vy = sinf(a);
        }
        f32 sp = ref * (0.10F + 0.14F * rndf(h)) * (1.0F + 0.25F * (f32)strength);
        p->v[0] = vx * sp, p->v[1] = vy * sp, p->v[2] = vz * sp;
        p->p[0] = pos.x, p->p[1] = pos.y, p->p[2] = pos.z;
        p->drag = 0.82F;
        p->life = 7.0F + rndf(h) * 6.0F + (f32)strength;
        p->size0 = ref * 0.09F, p->size1 = ref * 0.03F;
        p->len = 2.5F;   // the streak's length in frames of its velocity
        rgba(p->c0, c[2], 1.0F);
        rgba(p->c1, c[1], 0.0F);
    }
    if (el == VFXH_EL_FIRE)
        for (u32 i = 0; i < 5 + strength * 2; i++) {
            Part *p = part_new(h, inst);
            p->tex = TEX_SOFT, p->add = 1;
            p->p[0] = pos.x + rnds(h) * s * 0.3F, p->p[1] = pos.y + rnds(h) * s * 0.3F, p->p[2] = pos.z;
            p->v[0] = rnds(h) * ref * 0.02F, p->v[1] = ref * (0.02F + 0.03F * rndf(h));
            p->life = 16.0F + rndf(h) * 10.0F;
            p->size0 = s * 0.45F, p->size1 = s * 0.2F;
            const f32 smoke[3] = { 0.5F, 0.1F, 0.02F };
            rgba(p->c0, c[1], 0.9F);
            rgba(p->c1, smoke, 0.0F);
        }
    if (el == VFXH_EL_ELEC)
        for (u32 i = 0; i < 6; i++) {
            Part *p = part_new(h, inst);
            p->tex = TEX_STAR, p->add = 1;
            p->p[0] = pos.x + rnds(h) * s * 0.7F, p->p[1] = pos.y + rnds(h) * s * 0.7F, p->p[2] = pos.z;
            p->life = 4.0F + rndf(h) * 8.0F;
            p->size0 = s * 0.35F, p->size1 = s * 0.1F;
            p->rot = rndf(h) * 6.28F, p->spin = rnds(h) * 0.6F;
            rgba(p->c0, c[2], 1.0F);
            rgba(p->c1, c[1], 0.0F);
        }
    if (el == VFXH_EL_ICE || el == VFXH_EL_COIN)
        for (u32 i = 0; i < 6; i++) {
            Part *p = part_new(h, inst);
            p->tex = el == VFXH_EL_COIN ? TEX_STAR : TEX_SOFT, p->add = 1;
            p->p[0] = pos.x, p->p[1] = pos.y, p->p[2] = pos.z;
            p->v[0] = rnds(h) * ref * 0.08F, p->v[1] = ref * (0.03F + 0.06F * rndf(h));
            p->grav = ref * 0.008F;
            p->life = 18.0F + rndf(h) * 8.0F;
            p->size0 = s * 0.25F, p->size1 = s * 0.1F;
            rgba(p->c0, c[2], 1.0F);
            rgba(p->c1, c[1], 0.0F);
        }
    h->st.sparks++;
}

static void shield_hit(VfxHouse *h, u32 inst, Vec3 pos, f32 ref, const f32 *col)
{
    const f32 white[3] = { 1, 1, 1 };
    flash(h, inst, pos, TEX_STAR, ref * 0.9F, 1.5F, 8.0F, white, col, 1.0F);
    flash(h, inst, pos, TEX_RING, ref * 0.4F, 3.0F, 10.0F, white, col, 0.9F);
    h->st.shield_hits++;
}

static void clank(VfxHouse *h, u32 inst, Vec3 pos, f32 ref)
{
    const f32 white[3] = { 1, 1, 1 }, orange[3] = { 1.0F, 0.6F, 0.15F };
    flash(h, inst, pos, TEX_STAR, ref * 1.1F, 1.4F, 9.0F, white, orange, 1.0F);
    for (u32 i = 0; i < 10; i++) {
        Part *p = part_new(h, inst);
        p->tex = TEX_SOFT, p->add = 1, p->shape = SHAPE_STREAK;
        f32 a = rndf(h) * 6.2832F, sp = ref * (0.12F + 0.12F * rndf(h));
        p->p[0] = pos.x, p->p[1] = pos.y, p->p[2] = pos.z;
        p->v[0] = cosf(a) * sp, p->v[1] = sinf(a) * sp + ref * 0.05F;
        p->grav = ref * 0.012F, p->drag = 0.9F;
        p->life = 12.0F + rndf(h) * 6.0F;
        p->size0 = ref * 0.07F, p->size1 = ref * 0.03F;
        p->len = 2.0F;
        rgba(p->c0, white, 1.0F);
        rgba(p->c1, orange, 0.0F);
    }
    h->st.clanks++;
}

// Dust: soft grey-brown puffs at the feet, outward on a landing (both ways), backward on a dash's start.
static void dust(VfxHouse *h, u32 inst, Vec3 pos, f32 ref, f32 facing, bool land)
{
    u32 n = land ? 8 : 5;
    const f32 c0[3] = { 0.85F, 0.8F, 0.72F }, c1[3] = { 0.6F, 0.56F, 0.5F };
    for (u32 i = 0; i < n; i++) {
        Part *p = part_new(h, inst);
        p->tex = TEX_SOFT, p->add = 0, p->ztest = 1;
        f32 side = land ? (i & 1 ? 1.0F : -1.0F) : -facing;
        p->p[0] = pos.x + side * ref * 0.1F * rndf(h), p->p[1] = pos.y + ref * 0.05F, p->p[2] = pos.z + rnds(h) * ref * 0.15F;
        p->v[0] = side * ref * (0.02F + 0.035F * rndf(h)) * (land ? 1.0F : 1.3F);
        p->v[1] = ref * (0.004F + 0.01F * rndf(h));
        p->v[2] = rnds(h) * ref * 0.01F;
        p->drag = 0.9F;
        p->life = 18.0F + rndf(h) * 10.0F;
        p->size0 = ref * (0.18F + 0.08F * rndf(h)), p->size1 = ref * (0.42F + 0.15F * rndf(h));
        p->rot = rndf(h) * 6.28F, p->spin = rnds(h) * 0.05F;
        rgba(p->c0, c0, 0.55F);
        rgba(p->c1, c1, 0.0F);
    }
    h->st.dust++;
}

// The KO blast: a burst where the fighter left and long beams of the port's colour shooting back into
// the stage, the way the later games draw it, lingering about a second.
static void ko_blast(VfxHouse *h, u32 inst, Vec3 pos, Vec2 dir, f32 len, f32 ref, const f32 *col)
{
    const f32 white[3] = { 1, 1, 1 };
    flash(h, inst, pos, TEX_STAR, ref * 4.0F, 1.8F, 20.0F, white, col, 1.0F);
    flash(h, inst, pos, TEX_SOFT, ref * 3.0F, 2.0F, 30.0F, white, col, 1.0F);
    flash(h, inst, pos, TEX_RING, ref * 1.5F, 5.0F, 24.0F, white, col, 0.9F);
    for (u32 i = 0; i < 5; i++) {
        Part *p = part_new(h, inst);
        p->tex = TEX_SOFT, p->add = 1, p->shape = SHAPE_BEAM;
        f32 a = atan2f(dir.y, dir.x) + rnds(h) * (i ? 0.35F : 0.05F);
        p->dir[0] = cosf(a), p->dir[1] = sinf(a);
        p->p[0] = pos.x, p->p[1] = pos.y, p->p[2] = pos.z;
        p->len = len * (i ? 0.45F + 0.4F * rndf(h) : 1.0F);
        p->life = 40.0F + rndf(h) * 25.0F;
        p->size0 = ref * (i ? 1.2F : 2.6F), p->size1 = ref * (i ? 0.4F : 0.9F);
        rgba(p->c0, i ? col : white, 1.0F);
        rgba(p->c1, col, 0.0F);
    }
    for (u32 i = 0; i < 24; i++) {
        Part *p = part_new(h, inst);
        p->tex = TEX_STAR, p->add = 1;
        f32 a = atan2f(dir.y, dir.x) + rnds(h) * 1.2F, sp = ref * (0.2F + 0.5F * rndf(h));
        p->p[0] = pos.x, p->p[1] = pos.y, p->p[2] = pos.z;
        p->v[0] = cosf(a) * sp, p->v[1] = sinf(a) * sp;
        p->drag = 0.93F;
        p->life = 25.0F + rndf(h) * 25.0F;
        p->size0 = ref * 0.5F, p->size1 = ref * 0.1F;
        p->rot = rndf(h) * 6.28F, p->spin = rnds(h) * 0.2F;
        rgba(p->c0, white, 1.0F);
        rgba(p->c1, col, 0.0F);
    }
    h->st.kos++;
}

// --- the adapter -------------------------------------------------------------------------------------------

// An entity's game's units into the stage's (a mixed match: sm_units_to_stage, as its fighter is drawn).
// The house's particles live in the stage's units: an SSB64 fighter's ~30x larger numbers would
// otherwise fill a Melee stage's screen with one spark.
static f32 units_of(const World *w, const Entity *e) { return sm_units_to_stage(world_assets(w), e->game, w->rules.xg_size); }
static Vec3 v3k(Vec3 p, f32 k) { return (Vec3){ p.x * k, p.y * k, p.z * k }; }

static f32 fbits(u32 u)
{
    f32 f;
    memcpy(&f, &u, sizeof f);
    return f;
}
static u32 bitsf(f32 f)
{
    u32 u;
    memcpy(&u, &f, sizeof u);
    return u;
}

static bool h_want(void *self, const SimEvent *ev)
{
    (void)self;
    return ev->game == VFX_HOUSE_GAME && ev->kind >= VFXH_EV_HIT && ev->kind <= VFXH_EV_KO;
}

// The same effect when a resimulation repeats it: its kind and (hits) its element.
static bool h_same(void *self, const SimEvent *a, const SimEvent *b)
{
    (void)self;
    if (a->kind != b->kind || a->game != b->game) return false;
    return a->kind != VFXH_EV_HIT || (a->args[0] & 0xFF) == (b->args[0] & 0xFF);
}

static void h_spawn(void *self, FxInst *fi, const World *w, u32 age)
{
    VfxHouse *h = self;
    (void)w;
    const SimEvent *e = &fi->ev;
    u32 inst = ++h->next_inst ? h->next_inst : ++h->next_inst;
    fi->user = inst;
    h->seed = (u32)(fi->tick * 2654435761u) ^ (u32)(e->entity * 40503u) ^ (e->seq * 97u) ^ 0x9E3779B9u;
    if (!h->seed) h->seed = 1;
    Vec3 pos = { fbits(e->args[1]), fbits(e->args[2]), fbits(e->args[3]) };
    f32 ref = fbits(e->args[4]);
    if (!(ref > 0.0F)) ref = 10.0F;
    switch (e->kind) {
    case VFXH_EV_HIT: spark(h, inst, pos, e->args[0] & 0xFF, (e->args[0] >> 8) & 3, ref, (Vec2){ fbits(e->args[5]), fbits(e->args[6]) }); break;
    case VFXH_EV_SHIELD: {
        u32 port = e->args[0] & 3;
        shield_hit(h, inst, pos, ref, h->setup.port_rgb[port]);
        break;
    }
    case VFXH_EV_CLANK: clank(h, inst, pos, ref); break;
    case VFXH_EV_LAND: dust(h, inst, pos, ref, 1.0F, true); break;
    case VFXH_EV_DASH: dust(h, inst, pos, ref, fbits(e->args[5]), false); break;
    case VFXH_EV_KO: {
        u32 port = e->args[0] & 3;
        ko_blast(h, inst, pos, (Vec2){ fbits(e->args[5]), fbits(e->args[6]) }, fbits(e->args[7]), ref, h->setup.port_rgb[port]);
        break;
    }
    default: break;
    }
    // a spawn the display clock already passed: its particles catch up
    for (u32 a = 0; a < age && a < VFX_MAX_CATCHUP; a++)
        for (u32 i = 0; i < PARTS; i++)
            if (h->p[i].live && h->p[i].inst == inst) part_step(&h->p[i]);
}

static void h_cancel(void *self, FxInst *fi)
{
    VfxHouse *h = self;
    for (u32 i = 0; i < PARTS; i++) {
        Part *p = &h->p[i];
        if (p->live && p->inst == fi->user && p->life > p->age + 3.0F) p->life = p->age + 3.0F;
    }
    h->st.cancelled++;
}

static void h_step(void *self, const World *w)
{
    VfxHouse *h = self;
    h->world = w;
    for (u32 i = 0; i < PARTS; i++) part_step(&h->p[i]);
}

static void quad(VfxDrawList *dl, const VfxState *st, const f32 c[3], const f32 ax[3], const f32 ay[3], const u8 *col)
{
    f32 q[4][3];
    for (int k = 0; k < 3; k++) {
        q[0][k] = c[k] - ax[k] - ay[k];
        q[1][k] = c[k] + ax[k] - ay[k];
        q[2][k] = c[k] + ax[k] + ay[k];
        q[3][k] = c[k] - ax[k] + ay[k];
    }
    static const f32 uv[4][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } };
    u8 pr[4][4], env[4][4];
    for (int i = 0; i < 4; i++) memcpy(pr[i], col, 4), env[i][0] = col[0], env[i][1] = col[1], env[i][2] = col[2], env[i][3] = 0;
    vfx_dl_quad(dl, st, q, uv, pr, env);
}

static void h_draw(void *self, const World *w, const VfxView *view, VfxDrawList *dl)
{
    VfxHouse *h = self;
    // the camera's right, up and toward-viewer axes in world space
    const f32 R[3] = { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] };
    const f32 U[3] = { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] };
    const f32 F[3] = { view->inv_view[0][2], view->inv_view[1][2], view->inv_view[2][2] };
    // the shield bubbles of the house's fighters, from the World on display
    if (w && sim_ofc(w)->magic == SIM_MAGIC && h->tex[TEX_BUBBLE])
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *e = &w->entities[i];
            if (e->kind != SM_KIND_FIGHTER || !(h->setup.games & (1u << e->game))) continue;
            if (h->setup.own[e->game] & VFXH_OWN_BUBBLE) continue;
            if (h->setup.no_bubble[e->game] && h->setup.no_bubble[e->game](w, e)) continue;
            f32 k = units_of(w, e), r = e->hit.shield.radius * k;
            f32 hc[3] = { e->hit.shield.pos.x * k, e->hit.shield.pos.y * k, e->hit.shield.pos.z * k };
            if (e->game == SM_GAME_ULTIMATE && i < SM_MAX_ENTITIES) {   // claim ult.vfx.bubble-linger: the game's bubble stays ~4 ticks into a dodge (ult23/dodge 382-386)
                if (e->hit.shield.active && r > 0.0F) {
                    h->ubub[i].tick = w->tick, h->ubub[i].r = r, h->ubub[i].set = true;
                    memcpy(h->ubub[i].c, hc, sizeof hc);
                } else if (h->ubub[i].set && w->tick >= h->ubub[i].tick && w->tick - h->ubub[i].tick <= 3 && !getenv("SM_ULTFX_NOSOFT")) {
                    r = h->ubub[i].r;
                    hc[0] = h->ubub[i].c[0], hc[1] = h->ubub[i].c[1], hc[2] = h->ubub[i].c[2];
                } else continue;
            } else if (!e->hit.shield.active) continue;
            if (!(r > 0.0F)) continue;
            VfxState st = vfx_state_default();
            st.tex = h->tex[TEX_BUBBLE];
            st.flags = 0;
            u32 port = (u32)e->fighter.port & 3;
            u8 col[4];
            // Ultimate's bubble (ef_common SYS_SHIELD) is a milky white-grey disc in the game's frames (Eden ult11/s_shield), not the port's colour
            static const f32 kUltShield[3] = { 0.93F, 0.95F, 1.0F };
            if (e->game == SM_GAME_ULTIMATE) rgba(col, kUltShield, 0.5F);
            else rgba(col, h->setup.port_rgb[port], 0.55F);
            const f32 c[3] = { hc[0], hc[1], hc[2] };
            f32 ax[3], ay[3];
            for (int k = 0; k < 3; k++) ax[k] = R[k] * r, ay[k] = U[k] * r;
            if (e->game == SM_GAME_ULTIMATE && h->tex[TEX_UBUB_FILL] && h->tex[TEX_UBUB_RIM]) {
                // the game's bubble (Eden ult11/s_shield): the scene seen through a dark grey fill, ringed by a thin bright rim
                static const f32 kFill[3] = { 0.12F, 0.13F, 0.17F }, kRim[3] = { 1.0F, 1.0F, 1.0F }, kLing[3] = { 0.92F, 0.94F, 1.0F };
                u8 cf[4], cr[4];
                const bool ling = !e->hit.shield.active;   // (the dodge's bubble is a milky white one with a brighter rim: ult23/dodge 382-385)
                rgba(cf, ling ? kLing : kFill, 1.0F), rgba(cr, kRim, ling ? 1.0F : 0.85F);
                st.tex = h->tex[TEX_UBUB_FILL];
                quad(dl, &st, c, ax, ay, cf);
                st.tex = h->tex[TEX_UBUB_RIM];
                quad(dl, &st, c, ax, ay, cr);
                continue;
            }
            quad(dl, &st, c, ax, ay, col);
        }
    // particles, grouped by texture, blending and depth test (the live ones listed once, in slot order: the 24 groups
    // walked the whole pool each, 7 MB of reads a frame: 0.77 ms of a 1.4 GHz Celeron's main thread a frame, 0.12 now)
    u16 live[PARTS];   // (6 KB of stack: h_draw may run on more than one thread, a bake's and the app's)
    u32 nlive = 0;
    for (u32 i = 0; i < PARTS; i++)
        if (h->p[i].live) live[nlive++] = (u16)i;
    for (int zt = 1; zt >= 0; zt--)
        for (int add = 0; add < 2; add++)
            for (int t = 0; t < TEX_COUNT; t++) {
                VfxState st = vfx_state_default();
                st.tex = h->tex[t];
                st.blend = add ? VFX_BLEND_ADD : VFX_BLEND_ALPHA;
                st.flags = zt ? VFX_ZTEST : 0;
                for (u32 j = 0; j < nlive; j++) {
                    const Part *p = &h->p[live[j]];
                    if (p->tex != t || p->add != add || p->ztest != zt) continue;
                    f32 k = p->age / (p->life > 0.0F ? p->life : 1.0F);
                    u8 col[4];
                    for (int c = 0; c < 4; c++) col[c] = (u8)((f32)p->c0[c] + ((f32)p->c1[c] - (f32)p->c0[c]) * k);
                    f32 sz = p->size0 + (p->size1 - p->size0) * k;
                    f32 ax[3], ay[3], c[3] = { p->p[0], p->p[1], p->p[2] };
                    if (p->shape == SHAPE_BILLBOARD) {
                        f32 cs = cosf(p->rot) * sz, sn = sinf(p->rot) * sz;
                        for (int q = 0; q < 3; q++) ax[q] = R[q] * cs + U[q] * sn, ay[q] = -R[q] * sn + U[q] * cs;
                    } else {
                        // along the velocity (a streak) or the beam's direction, as wide as its size
                        f32 d[3] = { p->v[0], p->v[1], p->v[2] }, half;
                        if (p->shape == SHAPE_BEAM) {
                            memcpy(d, p->dir, sizeof d);
                            d[2] = 0.0F;
                            half = p->len * 0.5F;
                        } else {
                            half = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) * p->len * 0.5F + sz;
                        }
                        f32 l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                        if (l < 1e-6F) continue;
                        for (int q = 0; q < 3; q++) d[q] /= l;
                        // across: d x toward-viewer
                        f32 w3[3] = { d[1] * F[2] - d[2] * F[1], d[2] * F[0] - d[0] * F[2], d[0] * F[1] - d[1] * F[0] };
                        f32 wl = sqrtf(w3[0] * w3[0] + w3[1] * w3[1] + w3[2] * w3[2]);
                        if (wl < 1e-6F) continue;
                        for (int q = 0; q < 3; q++) ax[q] = d[q] * half, ay[q] = w3[q] / wl * sz;
                        if (p->shape == SHAPE_BEAM)
                            for (int q = 0; q < 3; q++) c[q] += d[q] * half;   // from the KO point into the stage
                        else
                            for (int q = 0; q < 3; q++) c[q] -= d[q] * (half - sz) * 0.5F;   // trailing its head
                    }
                    quad(dl, &st, c, ax, ay, col);
                }
            }
}

static void h_destroy(void *self)
{
    VfxHouse *h = self;
    for (int t = 0; t < TEX_COUNT; t++)
        if (h->tex[t] && h->gpu.tex_destroy) h->gpu.tex_destroy(h->gpu.user, h->tex[t]);
    free(h);
}

static u32 h_live(void *self)
{
    VfxHouse *h = self;
    u32 n = 0;
    for (u32 i = 0; i < PARTS; i++) n += h->p[i].live;
    return n;
}

VfxHouse *vfx_house_create(const VfxHouseSetup *setup, const VfxGpu *gpu)
{
    VfxHouse *h = calloc(1, sizeof *h);
    h->setup = *setup;
    if (gpu) h->gpu = *gpu;
    for (int t = 0; t < TEX_COUNT; t++) h->tex[t] = make_tex(h, t);
    h->seed = 1;
    return h;
}

VfxGame vfx_house_game(VfxHouse *h)
{
    VfxGame g = { h, h_want, h_same, h_spawn, h_cancel, NULL, h_step, h_draw, h_destroy, h_live, NULL };
    return g;
}

VfxHouseStats vfx_house_stats(const VfxHouse *h)
{
    VfxHouseStats s = h->st;
    s.particles = h_live((void *)h);
    return s;
}

// --- deriving the events from the World --------------------------------------------------------------------

static Hist *hist_at(VfxHouse *h, u64 tick) { return &h->hist[tick % HIST]; }

static void record(VfxHouse *h, const World *w, u64 tick)
{
    Hist *r = hist_at(h, tick);
    r->tick = tick;
    r->set = true;
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++) {
        const Entity *e = i < w->nentities ? &w->entities[i] : NULL;
        r->kind[i] = e ? (u8)e->kind : 0;
        r->sit[i] = e ? (u8)e->situation : 0;
        r->state[i] = e ? e->sm.id : 0;
        r->pos[i] = e ? e->posture.pos : (Vec3){ 0, 0, 0 };
    }
    memcpy(r->kos, w->rules.kos, sizeof r->kos);
}

static f32 size_of(const Entity *e)
{
    const Diamond *d = &e->coll.diamond;
    f32 hgt = d->top - d->bottom, wid = d->right - d->left;
    f32 s = hgt * 0.7F > wid * 1.2F ? hgt * 0.7F : wid * 1.2F;
    return s > 0.0F ? s : 8.0F;
}

static bool housed(const VfxHouse *h, const Entity *e) { return e && (e->kind == SM_KIND_FIGHTER) && (h->setup.games & (1u << e->game)); }
// A housed fighter whose game's own adapter doesn't play this kind (VfxHouseSetup.own).
static bool housed_for(const VfxHouse *h, const Entity *e, u32 kind)
{
    return housed(h, e) && (!(h->setup.own[e->game] & VFXH_OWN(kind)) || (h->setup.redirect[e->game] & VFXH_OWN(kind)));
}

// The adapter an event goes to: the house's, or the fighter's game's own where setup.redirect names the kind (an adapter playing the
// game's own effect for what the house derived: Ultimate's).
static GameId evgame(const VfxHouse *h, const World *w, s32 ent, u32 kind)
{
    GameId g = w->entities[ent].game;
    return g < SM_GAME_COUNT && (h->setup.redirect[g] & VFXH_OWN(kind)) ? g : (GameId)VFX_HOUSE_GAME;
}

static void emit(Vfx *v, u64 tick, s32 entity, u32 *seq, u32 kind, const u32 *args, u32 n, GameId game)
{
    SimEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.tick = (u32)tick;
    ev.entity = entity;
    ev.seq = VFXH_SEQ0 + (*seq)++;
    ev.game = game;
    ev.kind = kind;
    ev.nargs = n;
    memcpy(ev.args, args, sizeof(u32) * n);
    vfx_event(v, &ev);
}

// The point on a hitbox's sphere nearest a hurtbox (its capsule where the game placed one, else its
// bone's position): where the hit seems to land. In the stage's units: the hitbox is in its attacker's
// (ka into the stage's), the hurtbox in its victim's (kv).
static Vec3 contact(const Hitbox *hb, f32 ka, const Hurtbox *hu, f32 kv)
{
    Vec3 c = v3k(hb->pos, ka), t = hu ? v3k(hu->pos, kv) : c;
    if (hu && (hu->wa.x != 0.0F || hu->wa.y != 0.0F || hu->wb.x != 0.0F || hu->wb.y != 0.0F)) {
        Vec3 a = v3k(hu->wa, kv), b = v3k(hu->wb, kv), ab = { b.x - a.x, b.y - a.y, b.z - a.z };
        f32 l2 = ab.x * ab.x + ab.y * ab.y + ab.z * ab.z, s = 0.0F;
        if (l2 > 1e-9F) s = ((c.x - a.x) * ab.x + (c.y - a.y) * ab.y + (c.z - a.z) * ab.z) / l2;
        s = s < 0.0F ? 0.0F : s > 1.0F ? 1.0F : s;
        t = (Vec3){ a.x + ab.x * s, a.y + ab.y * s, a.z + ab.z * s };
    }
    Vec3 d = { t.x - c.x, t.y - c.y, t.z - c.z };
    f32 l = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z), r = hb->radius > 0.0F ? hb->radius * ka : 0.0F;
    if (l < 1e-6F) return c;
    f32 k = (r < l ? r : l) / l;
    return (Vec3){ c.x + d.x * k, c.y + d.y * k, c.z + d.z * k };
}

// The KO blast of body `ei` (port `port`) that stood at `before` the tick before: at the edge of the camera's area, pointing back into the stage.
static void emit_ko(VfxHouse *h, Vfx *v, const World *w, u64 tick, u32 *seq, s32 ei, u32 port, Vec3 before)
{
    const Stage *st = world_stage_for(w, SM_GAME_NONE);   // the stage in its own units
    f32 k = units_of(w, &w->entities[ei]);
    Vec3 p = v3k(before, k);
    Vec2 c = { 0, 0 }, dir = { 0, 1 }, normal = { 0, 1 };
    f32 len = 100.0F;
    if (st) {
        // the side it went out of (the largest overshoot of the blast zone): the blast's own axis points back in across that line
        const f32 ol = st->blast.left - p.x, orr = p.x - st->blast.right, ob = st->blast.bottom - p.y, ot = p.y - st->blast.top;
        if (ol >= orr && ol >= ob && ol >= ot) normal = (Vec2){ 1, 0 };
        else if (orr >= ob && orr >= ot) normal = (Vec2){ -1, 0 };
        else if (ot > ob) normal = (Vec2){ 0, -1 };
        // shown at the edge of the camera's area (where the screen ends, not the far blast zone), pointing back into the stage
        StageRect r = st->camera.right > st->camera.left && st->camera.top > st->camera.bottom ? st->camera : st->blast;
        c = (Vec2){ (r.left + r.right) * 0.5F, (r.bottom + r.top) * 0.5F };
        f32 bw = r.right - r.left, bh = r.top - r.bottom;
        len = (bw > bh ? bw : bh) * 0.6F;
        p.x = p.x < r.left ? r.left : p.x > r.right ? r.right : p.x;
        p.y = p.y < r.bottom ? r.bottom : p.y > r.top ? r.top : p.y;
    }
    Vec2 d = { c.x - p.x, c.y - p.y };
    f32 dl = sqrtf(d.x * d.x + d.y * d.y);
    if (dl > 1e-4F) dir = (Vec2){ d.x / dl, d.y / dl };
    u32 a[10] = { port & 3, bitsf(p.x), bitsf(p.y), bitsf(p.z), bitsf(size_of(&w->entities[ei]) * k), bitsf(dir.x), bitsf(dir.y), bitsf(len), bitsf(normal.x), bitsf(normal.y) };
    emit(v, tick, ei, &seq[ei], VFXH_EV_KO, a, 10, evgame(h, w, ei, VFXH_EV_KO));
}

void vfx_house_derive(VfxHouse *h, Vfx *v, const World *w, u64 tick)
{
    if (!h || !v || !w || sim_ofc(w)->magic != SIM_MAGIC) return;
    u32 seq[SM_MAX_ENTITIES];
    memset(seq, 0, sizeof seq);
    // the hit log: sparks, shield hits, clanks
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *he = &w->hitlog.ev[i];
        if (!SM_HEV_IS_CONTACT(he->kind)) continue;
        if (he->victim < 0 || he->victim >= w->nentities) continue;
        const Entity *vic = &w->entities[he->victim];
        const Entity *atk;
        const Hitbox *hb;
        Hitbox ghost_hb;
        u32 ghost_native[2] = { 0, 0 };
        bool ghost = false;
        if (he->attacker >= 0 && he->attacker < w->nentities && w->entities[he->attacker].kind != SM_KIND_NONE) {
            atk = &w->entities[he->attacker];
            if (he->hitbox < 0 || he->hitbox >= SM_HITBOXES) continue;
            hb = &atk->hit.hb[he->hitbox];
        } else {
            // the attacker was despawned by its own hit (a fireball, a laser): the game keeps its contact in the log event
            Vec3 c;
            f32 r;
            if (he->kind != SM_HEV_HIT || !h->setup.ghost[vic->game] || !h->setup.ghost[vic->game](he, &c, &r, ghost_native)) continue;
            memset(&ghost_hb, 0, sizeof ghost_hb);
            ghost_hb.pos = c, ghost_hb.radius = r;
            Vec3 pp;
            if (h->setup.ghost_prev[vic->game] && h->setup.ghost_prev[vic->game](he, &pp)) ghost_hb.pos_prev = pp, ghost_hb.state = SM_HB_SWEPT;
            atk = vic;   // (units and element table: the victim's game; a weapon of another game is not kept)
            hb = &ghost_hb;
            ghost = true;
        }
        // everything the events carry is in the stage's units (positions and the size they're drawn to)
        f32 ka = units_of(w, atk), kv = units_of(w, vic);
        u32 a[13];
        memset(a, 0, sizeof a);
        if (he->kind == SM_HEV_HIT && housed_for(h, vic, VFXH_EV_HIT)) {
            const Hurtbox *hu = he->other >= 0 && he->other < SM_HURTBOXES ? &vic->hit.hurt[he->other] : NULL;
            Vec3 p;
            if (!hu || atk->game != vic->game || !h->setup.contact[atk->game] || !h->setup.contact[atk->game](w, atk, hb, vic, hu, &p)) p = contact(hb, ka, hu, kv);
            else p = v3k(p, ka);
            // the outcome: its knockback and launch
            f32 kb = 0.0F, dmg = he->damage;
            Vec2 dir = { 0, 0 };
            for (u32 k = 0; k < w->hitlog.n; k++) {
                const HitEvent *o = &w->hitlog.ev[k];
                if (o->kind != SM_HEV_DAMAGE || o->victim != he->victim) continue;
                kb = o->knockback, dmg = o->damage > 0.0F ? o->damage : dmg;
                dir = o->launch;
                break;
            }
            u32 strength = kb >= 130.0F ? 3 : kb >= 80.0F ? 2 : kb >= 40.0F || dmg >= 12.0F ? 1 : 0;
            u32 el = h->setup.element ? h->setup.element(atk->game, hb->element) : VFXH_EL_NORMAL;
            a[0] = el | strength << 8;
            a[1] = bitsf(p.x), a[2] = bitsf(p.y), a[3] = bitsf(p.z);
            a[4] = bitsf(size_of(vic) * kv);
            a[5] = bitsf(dir.x), a[6] = bitsf(dir.y);
            if (ghost) a[7] = ghost_native[0], a[8] = ghost_native[1];
            else if (h->setup.native[atk->game] && (h->setup.redirect[atk->game] & VFXH_OWN(VFXH_EV_HIT))) h->setup.native[atk->game](atk, he->hitbox, &a[7]);
            a[9] = bitsf(dmg);   // (a trailing argument: the hit's damage as the victim took it)
            u32 na = 10;
            f32 rot[3];
            if (h->setup.hit_rot[atk->game] && (h->setup.redirect[atk->game] & VFXH_OWN(VFXH_EV_HIT)) && h->setup.hit_rot[atk->game](w, he, ghost ? NULL : atk, vic, p, dir, rot))
                a[10] = bitsf(rot[0]), a[11] = bitsf(rot[1]), a[12] = bitsf(rot[2]), na = 13;
            emit(v, tick, he->victim, &seq[he->victim], VFXH_EV_HIT, a, na, evgame(h, w, he->victim, VFXH_EV_HIT));
        } else if (he->kind == SM_HEV_SHIELD && housed_for(h, vic, VFXH_EV_SHIELD)) {
            Vec3 p = v3k(hb->pos, ka);
            a[0] = (u32)vic->fighter.port & 3;
            a[1] = bitsf(p.x), a[2] = bitsf(p.y), a[3] = bitsf(p.z);
            a[4] = bitsf(size_of(vic) * kv);
            emit(v, tick, he->victim, &seq[he->victim], VFXH_EV_SHIELD, a, 5, evgame(h, w, he->victim, VFXH_EV_SHIELD));
        } else if (he->kind == SM_HEV_CLANK && (housed_for(h, atk, VFXH_EV_CLANK) || housed_for(h, vic, VFXH_EV_CLANK))) {
            Vec3 p = v3k(hb->pos, ka);
            const Entity *f = atk->kind == SM_KIND_FIGHTER ? atk : vic;
            a[1] = bitsf(p.x), a[2] = bitsf(p.y), a[3] = bitsf(p.z);
            a[4] = bitsf(size_of(f) * units_of(w, f));
            emit(v, tick, he->attacker, &seq[he->attacker], VFXH_EV_CLANK, a, 5, evgame(h, w, he->attacker, VFXH_EV_CLANK));
        }
    }
    // transitions against the previous tick: landings, a dash's start, KOs
    const Hist *pv = tick ? hist_at(h, tick - 1) : NULL;
    if (pv && (!pv->set || pv->tick != tick - 1)) pv = NULL;
    for (s32 i = 0; pv && i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (!housed(h, e) || pv->kind[i] != SM_KIND_FIGHTER) continue;
        u32 a[8];
        memset(a, 0, sizeof a);
        f32 k = units_of(w, e);
        Vec3 p = v3k(e->posture.pos, k);
        a[1] = bitsf(p.x), a[2] = bitsf(p.y), a[3] = bitsf(p.z);
        a[4] = bitsf(size_of(e) * k);
        if (pv->sit[i] == SM_AIR && e->situation == SM_GROUND) {
            if (!housed_for(h, e, VFXH_EV_LAND)) continue;
            emit(v, tick, i, &seq[i], VFXH_EV_LAND, a, 5, evgame(h, w, i, VFXH_EV_LAND));
        } else if (!w->rules.enabled && pv->state[i] != e->sm.id && housed_for(h, e, VFXH_EV_KO) && h->setup.dead_state[e->game] && e->sm.id == h->setup.dead_state[e->game]) {
            // a replayed scenario has no stock rules (no KO counts): the Dead status's first tick is the KO
            emit_ko(h, v, w, tick, seq, i, (u32)e->fighter.port, pv->pos[i]);
        } else if (e->situation == SM_GROUND && pv->state[i] != e->sm.id && housed_for(h, e, VFXH_EV_DASH)) {
            const StateDef *sd = entity_state(w, e);
            const char *n = sd && sd->name ? sd->name : "";
            size_t l = strlen(n);
            // "Dash", "DASH", "Turn_Dash": the name ends in dash
            if (l >= 4 && (n[l - 4] | 32) == 'd' && (n[l - 3] | 32) == 'a' && (n[l - 2] | 32) == 's' && (n[l - 1] | 32) == 'h') {
                a[5] = bitsf((f32)e->posture.facing);
                emit(v, tick, i, &seq[i], VFXH_EV_DASH, a, 6, evgame(h, w, i, VFXH_EV_DASH));
            }
        }
    }
    if (pv && w->rules.enabled) {
        for (s32 port = 0; port < SM_MAX_PORTS; port++) {
            if (w->rules.kos[port] <= pv->kos[port]) continue;
            // the port's active body, where it was the tick before
            const PlayerBodies *pb = &w->players[port];
            s32 ei = pb->n && pb->active < pb->n ? pb->slot[pb->active] : -1;
            if (ei < 0 || ei >= w->nentities || !housed_for(h, &w->entities[ei], VFXH_EV_KO)) continue;
            emit_ko(h, v, w, tick, seq, ei, (u32)port, pv->pos[ei]);
        }
    }
    record(h, w, tick);
}

void vfx_house_loaded(VfxHouse *h, const World *w, u64 next_tick)
{
    if (h && w && next_tick) record(h, w, next_tick - 1);
}
