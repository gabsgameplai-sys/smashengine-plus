// brawl_art_pikmin.c — Olimar's Pikmin (wnPikminPikmin, weapon kind 67; ft_pikmin.rel = module 113 in our dumps, `m113:` in brawl_lift.py) and the queue
// they follow him in. The Pikmin are articles with their own status machine: the moveset's 65 actions (tools/brawltool ISO articles pikmin 0) are the
// states and their Change Action terms, the 59 subactions (per colour: PIKMIN_COLOR=n) the motions and attack hitboxes. What the code adds, ported here
// from the lifted listings (research/brawl/lift.md): the requirements 0x2710.. (distance to the trail or to the owner, behind, a mask), the kinetic types
// 32..57 (wnPikminKineticTransactor::changeKinetic m113:1dab8 and the energy update m113:20b38, brawl_art_pikmin_kin.c), the follow processes (m113:263dc..,
// brawl_art_pikmin_ai.c), the away/lost timers (m113:1b58c, 1b79c) and the owner's trail of positions (ftPikmin::processUpdate m113:a2a4 -> bcb0).
//
// Claims brawl.pikmin.*. The queue lives in the owner's Entity.pose (17 KB nothing in Brawl uses): rollback-safe, no heap.
#include "brawl_pikmin_int.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_damage.h"
#include "brawl_env.h"
#include "brawl_status.h"

bool brawl_pikmin_code(u8 code) { return code == BRAWL_ARTC_PIKMIN || code == BRAWL_ARTC_PCHAIN; }

// --- the weapon's constants (wnPikminPikminParamAccesser, m113:227ec) ---------------------------------------------------------------------------------
// IC-Basic 4000..4036 are floats of the general block (BrawlArticleDef.pk_blk, the struct's word at +120) at the word indexes below (the integers 24000..24007 sit
// between them), 4038..4064 the colour's record (pk_rec: word 1..18, 20..28; 24009 is its word 0 and 24010 its word 19).
static const u8 kGenF[37] = { 0, 1, 2, 3, 4, 5, 8, 9, 10, 11, 12, 13, 14, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 31, 32, 34, 36, 37, 38, 39, 40, 41, 42, 43, 44 };
static const u8 kGenI[8] = { 6, 7, 15, 28, 29, 30, 33, 35 };

static f32 u2f(u32 v)
{
    f32 f;
    memcpy(&f, &v, 4);
    return f;
}

f32 brawl_pk_f(const BrawlArticleDef *d, s32 id)
{
    if (!d) return 0.0F;
    if (id >= 4000 && id <= 4036) return u2f(d->pk_blk[kGenF[id - 4000]]);
    if (id >= 4038 && id <= 4064) {
        u32 i = (u32)(id - 4038);
        return u2f(d->pk_rec[i < 18 ? i + 1 : i + 2]);
    }
    return 0.0F;
}

s32 brawl_pk_i(const BrawlArticleDef *d, s32 id)
{
    if (!d) return 0;
    if (id >= 24000 && id <= 24007) return (s32)d->pk_blk[kGenI[id - 24000]];
    if (id == 24009) return (s32)d->pk_rec[0];
    if (id == 24010) return (s32)d->pk_rec[19];
    return 0;
}

// --- the owner's side: the trail and the queue (PkQueue in Entity.pose) ----------------------------------------------------------------------------------
PkQueue *brawl_pkq(Entity *o)
{
    _Static_assert(sizeof(PkQueue) <= sizeof(((Entity *)0)->pose), "PkQueue too big for Entity.pose");
    return (PkQueue *)&o->pose;
}

// ref: m113:100f0 — the class of the owner's status a Pikmin reads (LA-Basic 15 / 16): 0 standing, 1 walking, 2, 3 attacking ..., 4 in the air, 10 specials
static s32 owner_class(const Entity *o, s32 st, bool moving)
{
    switch (st) {
    case 0x1: case 0x3: case 0x4: case 0x5: case 0xA: case 0x1F: case 0x20: case 0x26: case 0x52: case 0x8C: case 0x90: case 0x91: case 0xC5: return 1;
    case 0x7: case 0x8: case 0x2C: case 0x2F: case 0x32: return 3;
    case 0xB: case 0xC: case 0xE: case 0xF: case 0x10: case 0x33: case 0x79: case 0x7A: case 0xAC: case 0xC3: case 0xC4: return 4;
    case 0x27: case 0x29: case 0xA1: return 2;
    case 0x45: case 0x49: return 8;
    case 0xB3: case 0xB4: case 0xBB: case 0xBC: return 6;
    case 0xB5: case 0xB7: case 0xB8: case 0xB9: case 0xBA: return 7;
    case 0xB6: return 5;
    case 0xDC: case 0xDD: case 0xDE: case 0xED: case 0xEF: case 0xF7: case 0xF8: case 0xF9: case 0x100: case 0x101: case 0x116: case 0x117: case 0x118: case 0x119: case 0x11A: return 10;
    case 0x73: case 0x74: case 0x75: case 0x80: case 0x81: case 0x92: case 0x93: case 0x94: case 0xC0: case 0xC2: return 9;
    default: break;
    }
    if (o->situation != SM_GROUND) return 4;
    return moving ? 1 : 0;
}

// ref: m113:10a34 — the flags byte of a trail record: 1 / 2 / 4 a landing, a jump or a hop just begun, 8 ..., 16 a floor that tilts away, 32 no pass-through, 64 stands
// on the ground still (the Pikmin ask them with requirement 0x2714)
static u8 owner_bits(s32 st, s32 prev, f32 frame)
{
    u8 b = 0;
    switch (st) {
    case 0x0: case 0x2C: case 0x2F: case 0x32: b |= 64; break;
    case 0x1: case 0x4: b |= 2; break;
    case 0x3: if (frame <= 15.0F) b |= 1; b |= 2; break;
    case 0x5: case 0x26: case 0x7C: case 0x7D: b |= 64; break;
    case 0x8: b |= 66; break;
    case 0xB: b |= 2; if (prev != 0xC && frame <= 15.0F) b |= 4; break;
    case 0xC: if (prev != 0xC && frame <= 15.0F) b |= 4; break;
    case 0x1F: case 0x20: case 0x61: case 0x90: case 0x91: if (frame <= 15.0F) b |= 1; b |= 66; break;
    case 0x7A: case 0xC4: if (frame <= 15.0F) b |= 4; break;
    default: break;
    }
    return b;
}

// The tick's record of the owner pushed on the trail (ref: ftPikmin::processUpdate m113:a2a4 -> bcb0, out of hitlag): where he is, his facing, the class and
// flags of his status.
static void ring_push(Entity *o, PkQueue *q)
{
    const BrawlExt *xo = brawl_cext(o);
    f32 spd = sm_sqrtf(o->kin.ch[0].x * o->kin.ch[0].x + o->kin.ch[0].y * o->kin.ch[0].y);
    s32 st = xo->status;
    PkRec r;
    r.x = o->posture.pos.x;
    r.y = o->posture.pos.y;
    r.lr = (s8)o->posture.facing;
    r.cls = (u8)owner_class(o, st, spd > 0.01F);
    r.bits = owner_bits(st, xo->prev_status, xo->frame);
    r._p = 0;
    if (!q->nring) {   // the first record fills the trail: he has stood here all along
        for (int i = 0; i < PK_RING; i++) q->ring[i] = r;
        q->nring = PK_RING;
    } else {
        for (int i = PK_RING - 1; i > 0; i--) q->ring[i] = q->ring[i - 1];
        q->ring[0] = r;
    }
}

// A Pikmin takes its place in the queue: LA-Float 2 / 3 the owner's place now, 4 / 5 the trail record it follows, LA-Basic 15 / 16 the classes of those two records,
// LA-Float 6 / 7 their facings, LA-Basic 17 the chosen record's flags (m113:1b30c)
static void assign_target(BrawlArtExt *x, const PkRec *newest, const PkRec *rec)
{
    LAF(x, 2) = newest->x;
    LAF(x, 3) = newest->y;
    LAI(x, 15) = newest->cls;
    LAF(x, 6) = (f32)newest->lr;
    LAF(x, 4) = rec->x;
    LAF(x, 5) = rec->y;
    LAF(x, 7) = (f32)rec->lr;
    LAI(x, 16) = rec->cls;
    LAI(x, 17) = rec->bits;
}

// ref: ftPikmin::processUpdate (m113:a2a4): out of hitlag, before the fighter's own update, the trail grows by his place and the queue is kept (m113:246e0): the
// Pikmin that are gone leave it, each takes the record (IC 4000 - 1 + slot x IC 4001) back
static Entity *pk_get(World *w, EntityHandle h)   // a live Pikmin of the handle, else NULL
{
    Entity *p = world_entity(w, h);
    return p && brawl_is_article(p) && brawl_cart(p)->code == BRAWL_ARTC_PIKMIN && !brawl_cart(p)->remove ? p : NULL;
}

static void list_clean(World *w, EntityHandle *l, s32 *n)
{
    s32 k = 0;
    for (s32 i = 0; i < *n; i++)
        if (pk_get(w, l[i])) l[k++] = l[i];
    *n = k;
}

static void list_drop(EntityHandle *l, s32 *n, s32 i)
{
    for (s32 k = i; k + 1 < *n; k++) l[k] = l[k + 1];
    (*n)--;
}


// ref: wnPikminPikmin status 21..24 (m113:18110): thrown, flung off, latched on, after it
static bool out_status(s32 st) { return st >= 21 && st <= 24; }

// ref: m113:18168 — whether a Pikmin can be used by a move: not dying (30, 31, 44) or in the air chasing him (14..19, 38..41), and within IC 4013 of its place
static bool can_use(World *w, const Entity *p)
{
    const BrawlArtExt *x = brawl_cart(p);
    s32 st = x->status;
    if (st == 30 || st == 31 || st == 44) return false;
    if ((st >= 14 && st <= 19) || (st >= 38 && st <= 41)) return false;
    f32 dx = LAF(x, 4) - p->posture.pos.x, dy = LAF(x, 5) - p->posture.pos.y;
    f32 dist = sm_sqrtf(dx * dx + dy * dy);
    return dist <= brawl_pk_f(brawl_art_def(w, p), 4013);
}

s32 brawl_pikmin_take(World *w, Entity *owner, s32 n)
{
    PkQueue *q = brawl_pkq(owner);
    for (s32 i = 0; i < q->nq && n > 0 && q->nact < PK_MAXACT;) {
        Entity *p = pk_get(w, q->q[i]);
        if (p && can_use(w, p)) {
            q->act[q->nact++] = q->q[i];
            list_drop(q->q, &q->nq, i);
            n--;
        } else {
            i++;
        }
    }
    return q->nact;
}

// ref: m113:b91c (ftPikmin, from its notifyEventChangeStatus m113:a42c, brawl_ft_olimar.c brawl_olimar_status_change): the Pikmin hidden at the
// ledge (status 51) come out where he is. Every trail record is moved to his place (m113:bb50) and the newest takes the class of his new
// status; each hidden Pikmin is put at his place facing his way, follows that place (LA-Float 4 / 5) with that class (LA-Basic 15), has LA-Bit 4
// set for the frame (its action 8's hide term needs it off: it does not hide again on the spot) and goes to `status` (8, the air follow), or for
// 0 to 0 when it lands on a floor there (Ground.attachGround) and to 10 when it does not; then the move's list joins the queue (m113:24558). Not made:
// the Pikmin's vf b4 call (unread; the probe's Pikmin come out 0.5 off his place, pushed out of the ledge's wall, sp_olimar_chain_air_far tick 826).
void brawl_pikmin_unhide(World *w, Entity *owner, s32 status)
{
    PkQueue *q = brawl_pkq(owner);
    const BrawlExt *xo = brawl_cext(owner);
    s32 cls = owner_class(owner, xo->status, false);
    for (int i = 0; i < q->nring; i++) q->ring[i].x = owner->posture.pos.x, q->ring[i].y = owner->posture.pos.y;
    if (q->nring) q->ring[0].cls = (u8)cls;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *p = &w->entities[i];
        if (!brawl_is_article(p) || brawl_cart(p)->code != BRAWL_ARTC_PIKMIN || brawl_cart(p)->remove || article_owner(w, p) != owner || brawl_cart(p)->status != 51) continue;
        BrawlArtExt *x = brawl_art(p);
        p->posture.pos = p->posture.pos_prev = v3(owner->posture.pos.x, owner->posture.pos.y, 0.0F);
        p->posture.facing = owner->posture.facing;
        LAF(x, 4) = owner->posture.pos.x;
        LAF(x, 5) = owner->posture.pos.y;
        LAI(x, 15) = cls;
        pk_la_set(x, 4, true);
        s32 st = status;
        if (status == 0) {   // (attachGround at his place: he stands on a floor when a getup ends)
            st = owner->situation == SM_GROUND ? 0 : 10;
            x->ground = owner->situation == SM_GROUND;
        }
        brawl_pikmin_command(w, p, st);
    }
    // m113:24558: the move's Pikmin (the Chain's) join the queue behind the others, each on its trail record (the next owner update's assign_target)
    for (s32 i = 0; i < q->nact && q->nq < PK_MAXQ; i++) q->q[q->nq++] = q->act[i];
    q->nact = 0;
}

bool brawl_pikmin_ground_hidden(s32 status)
{
    return status == 14 || status == 15 || status == 16 || status == 18 || status == 19 || status == 27 || status == 28 || status == 32;
}

Entity *brawl_pikmin_active(World *w, Entity *owner, s32 i)
{
    PkQueue *q = brawl_pkq(owner);
    return i >= 0 && i < q->nact ? pk_get(w, q->act[i]) : NULL;
}

void brawl_pikmin_command(World *w, Entity *p, s32 status)
{
    s32 st = brawl_art(p)->status;
    if (st == 30 || st == 31 || st == 44) return;   // (m113:1b19c: a dying Pikmin takes no other)
    if (brawl_art(p)->hitlag > 0 && !(st == 47 && status == 48)) {   // (the Chain's recall (47 to 48) is not held: the probe's Pikmin that hit a fighter on the Chain are in 48 at once, in their hitlag; claim brawl.pikmin.chain-hit-victim)   // (a request: Status.changeStatusRequest waits out the hitlag, the probe's Pikmin that hit stays in 16 for the hit's 11 frames)
        brawl_art(p)->req_status = status;
        return;
    }
    brawl_art_change_status(w, p, status);
    brawl_art(p)->pk_cmd = w->tick + 1u;
}

void brawl_pikmin_send_out(World *w, Entity *owner)
{
    (void)w;
    PkQueue *q = brawl_pkq(owner);
    for (s32 i = 0; i < q->nact; i++)
        if (q->nout < PK_MAXOUT) q->out[q->nout++] = q->act[i];
    q->nact = 0;
}

// ref: m113:24d94 — Pikmin Order: the queue regrouped by colour, from the colour in turn (LA ..+0x180) downward, each group in front of the last; the Pikmin that
// are away are called (status 25)
void brawl_pikmin_whistle(World *w, Entity *owner)
{
    PkQueue *q = brawl_pkq(owner);
    EntityHandle src[PK_MAXQ];
    s32 ns = q->nq;
    for (s32 i = 0; i < ns; i++) src[i] = q->q[i];
    EntityHandle dst[PK_MAXQ];
    s32 nd = 0;
    for (s32 pass = 0; pass < 5; pass++) {
        s32 col = (s32)q->order - pass;
        if (col < 0) col += 5;
        for (s32 i = 0; i < ns;) {
            Entity *p = pk_get(w, src[i]);
            if (p && brawl_cart(p)->pk_color == col) {
                for (s32 k = nd; k > 0; k--) dst[k] = dst[k - 1];   // (in front of what was sorted)
                dst[0] = src[i];
                nd++;
                list_drop(src, &ns, i);
                if (brawl_cart(p)->la_bit & 8u && brawl_cart(p)->status != 25 && brawl_cart(p)->status != 26) brawl_pikmin_command(w, p, 25);   // (away: called back)
            } else {
                i++;
            }
        }
    }
    for (s32 i = 0; i < ns; i++) dst[nd++] = src[i];
    for (s32 i = 0; i < nd; i++) q->q[i] = dst[i];
    q->nq = nd;
    Entity *f = nd ? pk_get(w, q->q[0]) : NULL;
    if (f) q->order = brawl_cart(f)->pk_color;
}

void brawl_pikmin_owner_update(World *w, Entity *o)
{
    PkQueue *q = brawl_pkq(o);
    ring_push(o, q);
    list_clean(w, q->q, &q->nq);
    list_clean(w, q->act, &q->nact);
    list_clean(w, q->out, &q->nout);
    // m113:246e0: the Pikmin out on their own that are done with the move (not thrown, flung or latched) rejoin the queue
    for (s32 i = 0; i < q->nout;) {
        Entity *p = pk_get(w, q->out[i]);
        if (p && !out_status(brawl_cart(p)->status) && q->nq < PK_MAXQ) {
            q->q[q->nq++] = q->out[i];
            list_drop(q->out, &q->nout, i);
        } else {
            i++;
        }
    }
    for (s32 i = 0; i < q->nq; i++) {
        Entity *p = pk_get(w, q->q[i]);
        BrawlArtExt *x = brawl_art(p);
        const BrawlArticleDef *d = brawl_art_def(w, p);
        s32 k = (s32)(brawl_pk_f(d, 4000) - 1.0F + (f32)i * brawl_pk_f(d, 4001));
        if (k >= q->nring) k = q->nring - 1;
        if (k < 0) k = 0;
        assign_target(x, &q->ring[0], &q->ring[k]);
    }
}

bool brawl_pikmin_available(World *w, const Entity *owner)   // Article Available (index 0): fewer than six Pikmin out (ftPikmin's list)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *a = &w->entities[i];
        if (brawl_is_article(a) && brawl_cart(a)->code == BRAWL_ARTC_PIKMIN && !brawl_cart(a)->remove && a->art.credit == entity_index(w, owner)) n++;
    }
    return n < 6;
}

// --- start ---------------------------------------------------------------------------------------------------------------------------------------
// ref: ftPikminTransactor::getPikminVariation (0x80A6B864, claim brawl.pikmin.variation): the colour of the next Pikmin, drawn by the weights of the floor's
// pullOutParam row (red 1, yellow 1, blue 1, white 0.5, purple 0.4), the last colour made counts nothing and the one before it half
static const f32 kWeights[5] = { 1.0F, 1.0F, 1.0F, 0.5F, 0.4F };
s32 brawl_pikmin_variation(World *w, Entity *o)
{
    BrawlExt *xo = brawl_ext(o);
    PkQueue *q = brawl_pkq(o);
    if (!q->init) {
        q->init = 1;
        xo->la_int[64] = xo->la_int[65] = -1;
    }
    f32 v[5], total = 0.0F;
    for (int i = 0; i < 5; i++) {
        v[i] = i == xo->la_int[64] ? 0.0F : i == xo->la_int[65] ? kWeights[i] * 0.5F : kWeights[i];
        total += v[i];
    }
    s32 r;
    if (total <= 0.0F) {
        r = xo->la_int[64];
    } else {
        f32 t = brawl_randf(w, o, "pikmin_variation");
        f32 pick = total * t;
        if (pick == 0.0F) pick = pick * t + 1e-07F;
        f32 acc = 0.0F;
        r = 0;
        for (;;) {
            if (r >= 5) {
                r = (s32)rng_gameplay(w, entity_index(w, o), "pikmin_variation_any", 5);
                break;
            }
            if (pick <= acc + v[r]) break;
            acc += v[r];
            r++;
        }
    }
    xo->la_int[65] = xo->la_int[64];
    xo->la_int[64] = r;
    return r;
}

// ref: wnPikminPikmin::activate (m113:17428) as ftPikminTransactor::activeArticle (0x80A6B454) calls it: the colour, in the status 3 (the pop out of the ground;
// the Entry's three come with RA-Bit 0, their slow rise), IC 4000 ahead of him; LA-Basic 6 its hit points (IC 24009), 13 -1, 5 the colour
void brawl_pikmin_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0)
{
    (void)from;
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->code == BRAWL_ARTC_PCHAIN) {
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);   // (the probe: it stands at the origin, its model on his hand)
        a->posture.scale = 1.0F;   // (its reach in IC 4002 steps of the world, not of the 0.77 an article has by default)
        return;
    }
    x->pk_color = x->ftype;
    a->posture.scale = 1.0F;
    LAI(x, 0) = (s32)entity_handle(w, owner);
    LAI(x, 5) = x->ftype;
    LAI(x, 6) = brawl_pk_i(d, 24009);
    LAI(x, 13) = -1;
    LAI(x, 14) = -1;
    LAI(x, 8) = 0;
    LAF(x, 4) = LAF(x, 5) = 0.0F;
    pk_la_set(x, 3, false);
    f32 off = brawl_ic_basic_f(w, owner, 4000);
    a->posture.facing = owner->posture.facing;
    a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x + (owner->posture.facing < 0 ? -off : off), owner->posture.pos.y, 0.0F);
    a->situation = SM_AIR;
    x->ground = 0;
    brawl_ext(owner)->ra_float[4] = 1.0F;   // ftPikminTransactor::activeArticle: his RA-Float 4 (SpecialNStart's Frame Speed Modifier) is the floor's pull-out rate
    x->ra_float[0] = 1.0F;   // the pop-out motion's rate (activate's last float -> RA-Float 0, its subaction's Frame Speed Modifier: the floor's pullOutParam row, 1.0 on Final Destination's)
    // the Entry's Generate Article is the slow rise; a Pluck (SpecialN's) is the quick one
    pk_ra_set(x, 0, brawl_cext(owner)->status == 270);
    *motion0 = -1;
    *status0 = 3;
    PkQueue *q = brawl_pkq(owner);   // (it joins the back of the queue as it is made)
    if (q->nq < PK_MAXQ) q->q[q->nq++] = entity_handle(w, a);
}
