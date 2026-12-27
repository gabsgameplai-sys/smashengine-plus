// brawl_art_pikmin_ai.c — Olimar's Pikmin: the status machine's code (the uniq processes wnPikminPikminStatusUniqProcess*, ft_pikmin.rel m113), the per-frame
// update (wnPikminPikmin::processUpdate m113:17be0, processFixPosition m113:1b3b4), the requirements 0x2710..0x2714 and the map. The moveset's actions are the
// states and their Change Action terms; what is here is what the game's code adds. Claims brawl.pikmin.*.
//
// The status table (read from the dump's live Pikmin, index = status + 36): 1 Turn, 6 GroundFollow, 8 AirFollow, 12 / 13 Jump, 23 SpecialSCling, 26 SpecialLwComp,
// 34 / 35 / 37..41 CatchCommon, 45 WaterFollow; the rest run on their scripts alone.
#include "brawl_pikmin_int.h"
#include "brawl_skel.h"
#include "brawl_math.h"
#include "brawl_env.h"
#include "brawl_status.h"
#include "brawl_damage.h"

static f32 dist_to(const Entity *a, f32 tx, f32 ty, s32 kind)   // m113:23e44: the distance to a point by kind: 0 |dx|, 1 the point above, 2 below, 3 straight
{
    f32 dx = tx - a->posture.pos.x, dy = ty - a->posture.pos.y;
    switch (kind) {
    case 0: return sm_absf(dx);
    case 1: return dy;
    case 2: return -dy;
    case 3: return sm_sqrtf(dx * dx + dy * dy);
    default: return 0.0F;
    }
}

// --- a status begins (wnPikminPikmin::notifyEventChangeStatus m113:183c8 and the uniq processes' initStatus) ----------------------------------------------
void brawl_pikmin_status(World *w, Entity *a, s32 status)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->code == BRAWL_ARTC_PCHAIN && status == 1) {   // ref: wnPikminChainStatusUniqProcessShoot::initStatus (m113:2d664): the count starts over
        x->ra_int[0] = 0;
        pk_ra_set(x, 1, false);
        return;
    }
    if (x->code != BRAWL_ARTC_PIKMIN || !d) return;
    s32 prev = x->prev_status;
    {   // ref: wnPikminPikmin::notifyEventChangeStatus (m113:183c8) -> Link.sendEventParents: leaving the reach (33) for anything but the hold (34) is a miss (1110: his Catch ends, RA-Bits 16 and 17);
        // the hold (34) going to its wait (35) tells him it holds (1109: Catch_Wait)
        Entity *o = article_owner(w, a);
        if (o && o->kind == SM_KIND_FIGHTER) {
            BrawlExt *ox = brawl_ext(o);
            if (prev == 33 && status != 34 && (ox->status == 0x34 || ox->status == 0x36 || ox->status == 0x38)) {
                ox->ra_bit[0] |= (1u << 16) | (1u << 17);
            } else if (prev == 34 && status == 35) {
                x->ra_bit &= ~0xFu;
                if (ox->status == 0x34 || ox->status == 0x36 || ox->status == 0x38) brawl_change_status(o->kind == SM_KIND_FIGHTER ? w : w, o, 0x39);
            }
        }
    }
    switch (status) {
    case 1: pk_ra_set(x, 0, prev == 33); break;
    case 21: x->ra_int[0] = -1; break;
    case 32: pk_ra_set(x, 0, false); break;   // (the reach waits for its own RA-Bit 0, its subaction's frame 8, whatever the Entry's pop-out left in it)
    // (the throw's RA-Bits 0..3 are cleared only by the pull's end, 34 -> 35, above: a hold entered from the pummel (37 -> 35) keeps the bits the throw set while
    // the pummel ran, and throws. Clearing them on every entry to 35 left a throw that began a few ticks before the Pikmin's pummel ended with nobody throwing:
    // the victim frozen in Capture_Thrown, fuzzer 2026-11-19; ref: m113:183c8, case old 34 / new 35 only)
    case 8: if (LAF(x, 4) != a->posture.pos.x) a->posture.facing = LAF(x, 4) > a->posture.pos.x ? 1 : -1; break;   // (the air follow turns to face its target: the probe's Pikmin that catch up in the air face the way they go)
    case 31: brawl_pk_kin_setup(w, a, 42); break;   // dying (action 31 has no kinetic event): the old speeds are gone, the motion's own translation sinks it (the probe)
    case 20: case 46: case 47: case 48:   // (in a hand or on the Chain: off the ground at once, the probe)
        if (status == 46) pk_la_set(x, 3, false);
        x->ground = 0;   // (the trace's flag only: its situation stays, the scripts of 19 and 28 leave to 10 when it is the air's)
        break;
    default: break;
    }
    // ref: soJostleModuleImpl::notifyEventChangeStatus: whether the status takes part in the jostle. The status data's bit (word 3 bit 1) does not fit the probe (the Pikmin
    // popping out above a standing one already pushes it, status 4 whose bit is clear), so it is every status but the ones in a hand, thrown or on the Chain (claim
    // brawl.pikmin.jostle)
    x->j_status = (u8)!((status >= 20 && status <= 24) || (status >= 46 && status <= 48));
    // the hit state of the status (Hit.setWhole of the status data's first word; 3 is asleep): m113:1901c
    x->pk_hit = pk_la_bit(x, 3) ? 0 : (u8)d->status_data[status < d->nactions ? status : 0][0];
    // the uniq processes' initStatus: GroundFollow (6) m113:263dc, AirFollow (8) m113:26ae4 and WaterFollow (45) m113:26de0 set the stuck check (RA-Basic 0 / 1 the
    // frames between checks, RA-Float 1 the distance that counts as stuck)
    if (status == 6) {
        x->ra_int[0] = x->ra_int[1] = 60;
        x->ra_float[1] = 20.0F;
    } else if (status == 8) {
        x->ground = 0;   // (afloat: it is not held to the floor under it)
        a->situation = SM_AIR;
        x->ra_int[0] = x->ra_int[1] = 90;
        x->ra_float[1] = 10.0F;
        pk_ra_set(x, 0, true);
    } else if (status == 45) {
        x->ra_int[0] = x->ra_int[1] = 90;
        pk_ra_set(x, 0, true);
    }
    // the kinetic type of the status data (Weapon::changeStatus -> Kinetic.changeKinetic): the byte at bit 13 of its fourth word
    s32 kin = (s32)((d->status_data[status < d->nactions ? status : 0][3] >> 13) & 0xFF);
    brawl_pk_kin_setup(w, a, kin);
}

// PSA 0E 00 Set Air/Ground on a Pikmin: the kinetic type
bool brawl_pikmin_event(World *w, Entity *a, u32 ev, const u32 *pr, u32 np)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_PIKMIN) return false;
    if ((ev >> 24) == 0x0E && ((ev >> 16) & 0xFF) == 0x00 && np >= 1) {
        brawl_pk_kin_setup(w, a, (s32)pr[1]);
        return true;
    }
    return false;
}

// --- one frame: wnPikminPikmin::processUpdate (m113:17be0) ------------------------------------------------------------------------------------------
void brawl_pikmin_act(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->code != BRAWL_ARTC_PIKMIN || !d || x->fresh) return;
    pk_la_set(x, 4, false);
    if (x->status == 23 && x->pk_clat > 0.0F) x->pk_clat -= 1.0F;   // (the clatter running down on its own)
    // m113:1b58c: the growth stages (LA-Basic 8: leaf, bud, flower) by the frames since it was made (LA-Basic 9): IC 4006 and IC 4007 (1200 and 2400)
    if (LAI(x, 8) < 2) {
        LAI(x, 9)++;
        if (LAI(x, 8) == 0 && (f32)LAI(x, 9) >= brawl_pk_f(d, 4006)) LAI(x, 8) = 1;
        else if (LAI(x, 8) == 1 && (f32)LAI(x, 9) >= brawl_pk_f(d, 4007)) LAI(x, 8) = 2;
    }
    // m113:1b79c: far from its place in the queue (IC 4002) it is away (LA-Bit 3) and counts down to its end (LA-Basic 7, IC 24000); near again (IC 4003) it is back
    s32 st = x->status;
    if (st != 51 && st != 46 && st != 47) {
        f32 dx = LAF(x, 4) - a->posture.pos.x, dy = LAF(x, 5) - a->posture.pos.y;
        f32 dist = sm_sqrtf(dx * dx + dy * dy);
        if (!pk_la_bit(x, 3)) {
            if (dist >= brawl_pk_f(d, 4002)) {
                pk_la_set(x, 3, true);
                LAI(x, 7) = brawl_pk_i(d, 24000);
                x->pk_hit = 0;
            }
        } else if (dist <= brawl_pk_f(d, 4003)) {
            pk_la_set(x, 3, false);
            x->pk_hit = (u8)d->status_data[st < d->nactions ? st : 0][0];
        }
        if (pk_la_bit(x, 3) && st != 30 && st != 31) {
            LAI(x, 7)--;
            if (LAI(x, 7) <= 0) brawl_art_change_status(w, a, 30);
        }
    }
    if (x->status != 45 && x->status != 43 && x->status != 44 && LAI(x, 12) >= 0) LAI(x, 12)--;
    LAF(x, 1) = 0.0F;
}

// --- the energies and the map ------------------------------------------------------------------------------------------------------------------------
bool brawl_pikmin_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_PIKMIN) return false;
    if (x->hitlag > 0) return true;
    brawl_pk_kin_update(w, a);
    f32 s[2];
    brawl_pk_sum_speed(x, s);
    if (x->en_on & 16u) {   // (the launch's wind energy is apart from the sum the kinetic types read)
        s[0] += x->pk_wind[0];
        s[1] += x->pk_wind[1];
    }
    // ref: soKineticEnergyJostle::updateEnergy: the push the last jostle pass left, and the depth (brawl_jostle.c)
    f32 jd = (x->en_on & 8u) ? x->j_disp : 0.0F;
    s[0] += jd;
    a->posture.pos.z = (x->en_on & 8u) ? x->j_z : 0.0F;
    a->posture.pos.x += s[0];
    a->posture.pos.y += s[1];
    x->speed[0] = ((x->en_on & 1u) ? x->mo.speed[0] : 0.0F) + jd + ((x->en_on & 16u) ? x->pk_wind[0] : 0.0F);
    x->speed[1] = ((x->en_on & 1u) ? x->mo.speed[1] : 0.0F) + ((x->en_on & 16u) ? x->pk_wind[1] : 0.0F);
    a->kin.ch[0] = v3(s[0], s[1], 0.0F);
    return true;
}

// The Pikmin walks the floor under it (Ground.setCorrect) while it has no gravity energy on; with one it falls and lands on the first floor it crosses.
void brawl_pikmin_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_PIKMIN) return;
    x->stage = 0;
    if (x->en_on & 4u) {
        if (x->gy[0] <= 0.0F) {
            Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y }, to = { a->posture.pos.x, a->posture.pos.y }, at;
            s32 line;
            if (env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) {
                a->posture.pos.y = at.y + 0.01F;   // (the ground shape rests 0.01 above the floor line)
                x->ground = 1;
                x->stage = 1;
                x->gy[0] = 0.0F;
                a->situation = SM_GROUND;
            } else {
                x->ground = 0;
                a->situation = SM_AIR;
            }
        } else {
            x->ground = 0;
            a->situation = SM_AIR;
        }
    } else if (x->status == 8 && !x->ground) {   // the air follow touching the floor (the probe: it goes 8 -> 10 -> 9 in one frame when it comes down on it)
        f32 dist;
        s32 line = env_floor_below(w, (Vec2){ a->posture.pos.x, a->posture.pos.y + 0.5F }, &dist);
        if (line >= 0 && dist >= -0.53F && dist <= -0.49F) {   // (on the floor to 0.02: a Pikmin stands 0.01 above its line)
            a->posture.pos.y = a->posture.pos.y + 0.5F + dist + 0.01F;
            x->ground = 1;
            x->stage = 1;
            a->situation = SM_GROUND;
        }
    } else if (x->ground) {
        f32 dist;
        s32 line = env_floor_below(w, (Vec2){ a->posture.pos.x, a->posture.pos.y + 0.5F }, &dist);
        if (line < 0 || dist < -1.5F) {
            x->ground = 0;
            a->situation = SM_AIR;
        } else {
            a->posture.pos.y = a->posture.pos.y + 0.5F + dist + 0.01F;
            x->stage = 1;
        }
    }
    // the uniq processes' execFixPosCounter (before the scripts): the follow processes' stuck check (m113:26470) and what they do with it
    if (x->status == 6 || x->status == 8 || x->status == 45) {
        if (x->ra_int[0] >= 0) {
            x->ra_int[0]--;
            f32 e1 = a->posture.pos.x - a->posture.pos_prev.x - ((x->en_on & 1u) ? x->mo.speed[0] : 0.0F);   // (what its own energy did not move: blocked)
            x->ra_float[0] += e1 * e1;
        } else if (!pk_ra_bit(x, 1)) {
            if (!pk_ra_bit(x, 0) || pk_la_bit(x, 3)) {
                x->ra_int[0] = x->ra_int[1];
                if (x->ra_float[0] <= 25.0F) {
                    f32 dx = a->posture.pos.x - LAF(x, 4), dy = a->posture.pos.y - LAF(x, 5);
                    if (dx * dx + dy * dy >= x->ra_float[1] * x->ra_float[1]) pk_ra_set(x, 1, true);
                }
                x->ra_float[0] = 0.0F;
            }
        }
    }
    if (x->status == 6 && pk_ra_bit(x, 1)) {   // stuck on the ground: down through the platform it stands on if its trail is well below, else a jump
        pk_ra_set(x, 1, false);
        if (LAF(x, 5) - a->posture.pos.y < -5.0F && x->ground && (a->coll.floor_flags & SM_SURF_PASS)) brawl_art_change_status(w, a, 11);
        else brawl_art_change_status(w, a, 12);
    } else if (x->status == 8) {
        if (pk_ra_bit(x, 1)) {
            pk_ra_set(x, 1, false);
            brawl_art_change_status(w, a, 10);
        } else if (dist_to(a, LAF(x, 4), LAF(x, 5), 3) < brawl_pk_f(brawl_art_def(w, a), 4004) && (LAI(x, 16) == 0 || LAI(x, 16) == 1 || LAI(x, 16) == 3)) {
            brawl_art_change_status(w, a, 10);
        }
    } else if (x->status == 45 && x->ground) {
        brawl_art_change_status(w, a, 6);
    }
}

// After the scripts (the uniq processes' execFixPos, and processFixPosition's own for status 7)
void brawl_pikmin_fixpos(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->code == BRAWL_ARTC_PCHAIN) return;   // (its reach runs with his move: brawl_chain_hand, before the Pikmin on it are placed)
    if (x->code != BRAWL_ARTC_PIKMIN || !d) return;
    // m113:1b3b4: the walk (7) with its trail behind it and the owner's facing behind too turns (1)
    if (x->status == 7) {
        f32 lr = (f32)a->posture.facing;
        if (lr * (LAF(x, 4) - a->posture.pos.x) < 0.0F && lr * LAF(x, 6) < 0.0F) {
            x->mo.speed[0] = x->mo.speed[1] = 0.0F;
            x->gy[0] = 0.0F;
            brawl_art_change_status(w, a, 1);
            return;
        }
    }
    // m113:25d40 Jump (12 / 13): near its trail (IC 4004) while the owner stands, walks or attacks it lands (9) if it is coming down, else it follows through the air (8)
    if ((x->status == 12 || x->status == 13) && dist_to(a, LAF(x, 4), LAF(x, 5), 3) < brawl_pk_f(d, 4004)) {
        s32 c = LAI(x, 15);
        if (c == 0 || c == 1 || c == 3) {
            f32 s[2];
            brawl_pk_sum_speed(x, s);
            if (s[1] <= 0.0F && x->stage) brawl_art_change_status(w, a, 9);
        } else {
            brawl_art_change_status(w, a, 8);
        }
    }
}

// --- requirements ----------------------------------------------------------------------------------------------------------------------------------
bool brawl_pikmin_motion_ended(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (!d) return false;
    if (x->motion < 0 || x->motion >= BRAWL_ART_SUBS || !d->clip[x->motion]) return true;
    f32 len = world_clip(w, d->clip[x->motion])->length;
    return x->frame >= len && !(d->sub_flags[x->motion] & 0x02);
}

// ref: wnPikminPikminGeneralTermDecideModuleImpl::checkEstablishSub (m113:23340): 10000 the distance to its trail by kind (args: the least, the kind, 3 straight),
// 10001 the same to its owner, 10002 / 10003 its trail / the owner's place is behind it, 10004 a bit of the trail record's flags (LA-Basic 17)
bool brawl_pikmin_requirement(World *w, Entity *a, u32 req, const u32 *pr, u32 np, bool *v)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_PIKMIN) return false;
    u32 id = req & 0xFFFF;
    f32 lr = (f32)a->posture.facing;
    switch (id) {
    case 0x01: *v = brawl_pikmin_motion_ended(w, a); return true;
    case 0x06: *v = x->ground && (a->coll.floor_flags & SM_SURF_PASS) != 0; return true;
    case 0x2E: *v = x->pk_clat <= 0.0F; return true;   // Controller.getClatterTime <= 0: shaken off its victim
    case 0x0C:
        *v = np >= 1 && (pr[1] & 8) ? x->stage != 0 && x->ground : x->stage != 0;
        return true;
    case 10000: case 10001: {
        f32 least = np >= 1 ? brawl_art_pair_f(w, a, pr[0], pr[1]) : 0.0F;
        s32 kind = np >= 2 ? brawl_art_pair_i(w, a, pr[2], pr[3]) : 3;
        f32 tx = LAF(x, 4), ty = LAF(x, 5);
        if (id == 10001) {
            Entity *o = article_owner(w, a);
            if (!o) { *v = false; return true; }
            tx = o->posture.pos.x;
            ty = o->posture.pos.y;
        }
        *v = dist_to(a, tx, ty, kind) >= least;
        return true;
    }
    case 10002: *v = (LAF(x, 4) - a->posture.pos.x) * lr < 0.0F; return true;
    case 10003: *v = (LAF(x, 2) - a->posture.pos.x) * lr < 0.0F; return true;
    case 10004: {
        s32 mask = np >= 1 ? brawl_art_pair_i(w, a, pr[0], pr[1]) : 0;
        *v = (LAI(x, 17) & mask) != 0;
        return true;
    }
    default: return false;
    }
}

// Statuses 23 / 24 (clinging, and the attack on it): the model is on the part of the victim it clung to (a model constraint: the game keeps the article's own place
// where it was); the hitboxes on node 0 follow it. Approximate (the game's offset on the part is not known: divergence brawl.pikmin.cling-place).
// Status 47 (the Chain's reach): the Pikmin hang on the chain at 10 apart, the first at its tip, the chain going out at IC 4002 a frame at the angle IC 4001 from his
// hand node (the probe: the hitbox 3.61 from node 41 along the chain, claim brawl.pikmin.chain-hit)
// The air tether (Air_Lasso_Reach .. Rewind): the Chain is a straight line from his hand (his place and 12 up, the point the reach is measured from) to the ledge's point,
// the Pikmin on it 10 apart from the ledge end, their tops outward (draw and hitbox place; divergence brawl.pikmin.chain-rope: the game's rope is a Havok chain)
static bool tether_place(const Entity *o, s32 k, Vec3 *p, f32 *roll)
{
    if (o->kind != SM_KIND_FIGHTER) return false;
    const BrawlExt *ox = brawl_cext(o);
    if (ox->status < 0x80 || ox->status > 0x82) return false;
    f32 hx = o->posture.pos.x, hy = o->posture.pos.y + 12.0F;
    f32 dx = hx - ox->cliff_pos.x, dy = hy - ox->cliff_pos.y, len = sm_sqrtf(dx * dx + dy * dy);
    if (!(len > 0.001F)) return false;
    f32 d = 10.0F * (f32)k;
    if (d > len) d = len;
    f32 ux = dx / len, uy = dy / len;   // from the ledge toward his hand
    *p = v3(ox->cliff_pos.x + ux * d, ox->cliff_pos.y + uy * d, 0.0F);
    *roll = -BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(-ux, -uy));
    return true;
}

// Drawn only: a Pikmin of the Chain while the Chain holds a ledge (Air_Lasso_Reach .. Rewind). The game lays the Pikmin end to end from the ledge to his hand, each
// stretched over its share of the line, its top toward the ledge (the game's frames of sp_olimar_chain_air_one: one blue Pikmin from his hand to the ledge, its
// leaf at the ledge). `*p` is its feet's place (the end toward his hand), `*len` its share of the line. Claim brawl.pikmin.chain-draw
static bool tether_draw_place(const Entity *o, s32 k, s32 n, Vec3 *p, f32 *roll, f32 *len)
{
    if (o->kind != SM_KIND_FIGHTER || n < 1) return false;
    const BrawlExt *ox = brawl_cext(o);
    if (ox->status < 0x80 || ox->status > 0x82) return false;
    // (from his hand, about 7 over his place in the hang, to a little past the ledge's corner: the game's frames of sp_olimar_chain_air_near 270..350 show the
    // last Pikmin's leaf on the corner and the first at his hand; ours ended 12 up at his helmet and a leaf short of the corner)
    f32 hx = o->posture.pos.x, hy = o->posture.pos.y + 7.0F;
    f32 dx = hx - ox->cliff_pos.x, dy = hy - ox->cliff_pos.y, l = sm_sqrtf(dx * dx + dy * dy);
    if (!(l > 0.001F)) return false;
    f32 ux = dx / l, uy = dy / l;
    const f32 past = 2.0F, cx0 = ox->cliff_pos.x - ux * past, cy0 = ox->cliff_pos.y - uy * past;
    l += past;
    f32 seg = l / (f32)n, d = seg * (f32)(k + 1);
    *p = v3(cx0 + ux * d, cy0 + uy * d, 0.0F);
    *roll = -BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(-ux, -uy));
    *len = seg;
    return true;
}

bool brawl_pikmin_chain_draw_place(const World *w, const Entity *a, Vec3 *p, f32 *roll, f32 *len)
{
    *len = 0.0F;
    Entity *o = article_owner((World *)w, a);
    if (!o) return false;
    const PkQueue *q = brawl_pkq(o);
    s32 k = -1, n = 0;
    for (s32 i = 0; i < q->nact; i++) {
        const Entity *pi = world_entity((World *)w, q->act[i]);
        if (pi && (brawl_cart(pi)->status == 47 || brawl_cart(pi)->status == 48)) {
            if (q->act[i] == entity_handle(w, a)) k = n;
            n++;
        }
    }
    if (k >= 0 && tether_draw_place(o, k, n, p, roll, len)) return true;
    return brawl_pikmin_chain_place(w, a, p, roll);
}

bool brawl_pikmin_chain_place(const World *w, const Entity *a, Vec3 *p, f32 *roll)
{
    Entity *o = article_owner((World *)w, a);
    if (!o) return false;
    const PkQueue *q = brawl_pkq(o);
    s32 k = -1;
    for (s32 i = 0; i < q->nact; i++)
        if (q->act[i] == entity_handle(w, a)) k = i;
    if (k >= 0 && tether_place(o, k, p, roll)) return true;
    const Entity *c = brawl_owner_article((World *)w, o, 2);
    if (k < 0 || !c) return false;
    const BrawlArtExt *cx = brawl_cart(c);
    f32 d = cx->la_float[0] - 10.0F * (f32)(k + 1);
    if (d < 0.0F) d = 0.0F;
    f32 lr = (f32)o->posture.facing;
    *p = v3(cx->la_float[1] + 0.64278764F * lr * d, cx->la_float[2] + 0.76604444F * d, cx->la_float[3]);
    *roll = -0.69813170F * lr;   // (40 degrees off the vertical toward his facing)
    return true;
}

bool brawl_pikmin_hit_pos(const World *w, const Entity *a, s16 bone, Vec3 off, Vec3 *p)
{
    const BrawlArtExt *x = brawl_cart(a);
    if (x->code != BRAWL_ARTC_PIKMIN) return false;
    if (x->status == 47) {
        Entity *o = article_owner((World *)w, a);
        if (!o) return false;
        const PkQueue *q = brawl_pkq(o);
        s32 k = -1;
        for (s32 i = 0; i < q->nact; i++)
            if (q->act[i] == entity_handle(w, a)) k = i;
        const Entity *c = brawl_owner_article((World *)w, o, 2);
        f32 rl;
        if (k >= 0 && tether_place(o, k, p, &rl)) return true;
        if (k < 0 || !c) return false;
        const BrawlArtExt *cx = brawl_cart(c);
        f32 d = cx->la_float[0] - 10.0F * (f32)(k + 1);
        if (d < 0.0F) d = 0.0F;
        f32 lr = (f32)o->posture.facing;
        *p = v3(cx->la_float[1] + 0.64278764F * lr * d, cx->la_float[2] + 0.76604444F * d, cx->la_float[3]);
        return true;
    }
    if ((x->status != 23 && x->status != 24) || bone > 0 || x->pk_vic < 0) return false;
    const Entity *v = world_entity((World *)w, x->pk_vic);
    if (!v || v->kind != SM_KIND_FIGHTER || x->pk_part < 0 || x->pk_part >= SM_HURTBOXES) return false;
    Vec3 r = v->hit.hurt[x->pk_part].pos;
    *p = v3(r.x + off.z * (f32)a->posture.facing, r.y + off.y, r.z);
    return true;
}

// The clinging Pikmin's attack hitbox (subaction 39, on its node 0): the game's model is constrained to the victim's hit node with its orientation (setModelConstraintPosOrt
// flags 3), so the hitbox sits at the victim node's matrix applied to a fixed offset, (0, 0.015, 1.97) of the node's frame: 12 hits of sp_olimar_throw on a Fox part
// (the offset is constant to 3 digits in the part's own matrix, 1.8 off in depth before). Only the hitbox: the Pikmin's draw and its hurt capsule stay at the part
// (brawl_pikmin_hit_pos). ref: wnPikminPikminStatusUniqProcessSpecialSCling / notifyEventCollisionSearch (m113:1a314)
bool brawl_pikmin_cling_hit(const World *w, const Entity *a, s16 bone, Vec3 *p)
{
    const BrawlArtExt *x = brawl_cart(a);
    if (x->code != BRAWL_ARTC_PIKMIN || (x->status != 23 && x->status != 24) || bone > 0 || x->pk_vic < 0) return false;
    const Entity *v = world_entity((World *)w, x->pk_vic);
    if (!v || v->kind != SM_KIND_FIGHTER || x->pk_part < 0 || x->pk_part >= SM_HURTBOXES) return false;
    s16 vb = v->hit.hurt[x->pk_part].bone;
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, v, m);
    if (vb < 0 || (u32)vb >= nb) return false;
    *p = mat43_apply(&m[vb], v3(0.0F, 0.015F, 1.97F));
    return true;
}

// The node of the Pikmin that holds a victim (the catch box's bone, 5; the probe: the victim's XRotN stands on it): its matrix in the world, false when he holds none
bool brawl_pikmin_hold_node(const World *w, const Entity *owner, Mat43 *out)
{
    const Entity *p = brawl_pikmin_active((World *)w, (Entity *)owner, 0);
    if (!p) return false;
    Mat43 m[64];
    u32 nb = brawl_art_pose_at(w, p, brawl_cart(p)->frame, m);
    if (nb <= 5) return false;
    *out = m[5];
    return true;
}

// ref: ftPikminStatusUniqProcessSpecialHi::execFixPos / processUpdate (m113:134d8, m113:1386c): while the move runs every Pikmin of the chain makes for his place
// (node 0); the chain's base is his hand node (RHaveN, 41) and a fixed offset (the probe: 2.30 forward, 2.78 up, 0.16 deep of it)
void brawl_chain_hand(World *w, Entity *owner)
{
    Entity *c = brawl_owner_article(w, owner, 2);
    for (s32 i = 0; i < 8; i++) {
        Entity *p = brawl_pikmin_active(w, owner, i);
        if (!p) break;
        brawl_art(p)->la_float[4] = owner->posture.pos.x;
        brawl_art(p)->la_float[5] = owner->posture.pos.y;
    }
    if (!c) return;
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, owner, m);
    if (nb <= 41) return;
    f32 lr = (f32)owner->posture.facing;
    BrawlArtExt *cx = brawl_art(c);
    cx->la_float[1] = m[41].m[3][0] + 2.30F * lr;
    cx->la_float[2] = m[41].m[3][1] + 2.78F;
    cx->la_float[3] = m[41].m[3][2] + 0.16F;
    brawl_chain_fixpos(w, c);
}

// ref: wnPikminChainStatusUniqProcessShoot (m113:2d664..): status 1 counts a reach of IC 4002 (5) a frame until it is IC 10 times the Pikmin it carries long (LA-Basic 7),
// then goes to status 2 and tells its owner (event 2109: the Pikmin of the chain in 46 / 47 go to 48). The chain's values are the article's parameter block (+52:
// 12, 50, 5, 10, 3.5; IC 4001 is the angle, in degrees)
void brawl_chain_fixpos(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_PCHAIN || x->status != 1 || x->remove) return;
    Entity *o = article_owner(w, a);
    if (!o || x->la_int[2] == (s32)w->tick) return;   // (once a frame: his fixpos may have run it already, the frame it was sent out)
    x->la_int[2] = (s32)w->tick;
    x->ra_int[0]++;
    if (pk_ra_bit(x, 1)) {
        brawl_art_change_status(w, a, 2);
        x->la_int[3] = 1;   // (the event 2109 is his to take, in his fixpos: chain_go)
        return;
    }
    f32 e1 = 5.0F * (f32)x->ra_int[0], e2 = 10.0F * (f32)x->la_int[0];
    if (e1 >= e2) {
        e1 = e2;
        pk_ra_set(x, 1, true);
    }
    x->la_float[0] = e1;
}

// --- the throw lands (claim brawl.pikmin.latch) -------------------------------------------------------------------------------------------------------
// ref: wnPikminPikmin::notifyEventCollisionSearch (m113:1a314) and the status 21 check (m113:1a50c): the thrown Pikmin's Inert Collision (a sphere of 6 on its
// node 0, 3 up: the subaction 38's 06 10) meets an opponent's part: the first part by number in it is the one it clings to (status 23); the clatter that shakes it
// off lasts IC 24003 less the victim's damage (not below 0) plus IC 24004 frames
bool brawl_pikmin_search(World *w, Entity *a, Entity *vic)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_PIKMIN || x->status != 21 || x->remove || x->fresh) return false;
    Entity *o = article_owner(w, a);
    if (vic == o || vic->kind != SM_KIND_FIGHTER) return false;
    const HitBody *body = &vic->hit.body;
    if (body->state >= 2 || body->timed >= 2) return false;
    Vec3 c = v3(a->posture.pos.x, a->posture.pos.y + 3.0F, 0.0F);
    for (u32 j = 0; j < body->nhurt && j < SM_HURTBOXES; j++) {
        const Hurtbox *hu = &vic->hit.hurt[j];
        if (hu->state == SM_HURT_NONE) break;
        if (hu->state == SM_HURT_INTANGIBLE || !hit_test_capsules(c, c, 6.0F, hu->wa, hu->wb, hu->radius)) continue;
        x->pk_vic = (s32)entity_handle(w, vic);
        x->pk_part = (s16)j;
        x->pk_bone = hu->bone;
        {   // Controller.startClatter(IC 24003 less the victim's damage + IC 24004, 1.0 a frame)
            const BrawlArticleDef *d = brawl_art_def(w, a);
            f32 left = (f32)brawl_pk_i(d, 24003) - vic->fighter.percent;
            if (left < 0.0F) left = 0.0F;
            x->pk_clat = left + (f32)brawl_pk_i(d, 24004);
        }
        x->pk_latch = w->tick + 1;
        brawl_art_change_status(w, a, 23);
        return true;
    }
    return false;
}

// --- IC-Basic of a Pikmin (soValueAccesser for a weapon) ---------------------------------------------------------------------------------------------
s32 brawl_pikmin_ic_i(World *w, const Entity *a, u32 idx)
{
    const BrawlArtExt *x = brawl_cart(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (idx >= 24000) return brawl_pk_i(d, (s32)idx);
    if (idx >= 4000 && idx <= 4064) return (s32)brawl_pk_f(d, (s32)idx);
    if (idx == 20000) return x->motion;
    if (idx == 23) {   // the speed's y (Kinetic.getSumSpeed)
        f32 s[2];
        brawl_pk_sum_speed(x, s);
        return (s32)s[1];
    }
    return 0;
}

f32 brawl_pikmin_ic_f(World *w, const Entity *a, u32 idx)
{
    const BrawlArtExt *x = brawl_cart(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (idx >= 4000 && idx <= 4064) return brawl_pk_f(d, (s32)idx);
    if (idx == 23) {
        f32 s[2];
        brawl_pk_sum_speed(x, s);
        return s[1];
    }
    return (f32)brawl_pikmin_ic_i(w, a, idx);
}

// ref: wnPikminPikminSwitchDecideModuleImpl (m113:23140) Switch 1000: from the base motion (the switch's operand) it draws the next idle motion by the weights of
// the struct's table (soParamUtility::getRandomMotionKind) and that is the case; from any other it goes back to the base (case 0)
s32 brawl_pikmin_switch(World *w, Entity *a, s32 base)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (!d || x->motion != base) return 0;
    u32 total = 0;
    for (u32 i = 0; i + 1 < 14 && (s32)d->pk_wait[i] != -1; i += 2) total += d->pk_wait[i + 1];
    if (!total) return 0;
    u32 r = rng_gameplay(w, entity_index(w, a), "wait_motion", total);
    u32 acc = 0;
    for (u32 i = 0; i + 1 < 14 && (s32)d->pk_wait[i] != -1; i += 2) {
        acc += d->pk_wait[i + 1];
        if (r < acc) return (s32)d->pk_wait[i] - base;
    }
    return 0;
}

// --- a Pikmin hit by an opponent (claims brawl.pikmin.hurt, brawl.pikmin.hurt-area) ---------------------------------------------------------------------
// A Pikmin's hit area (claim brawl.pikmin.hurt-area): the lifted hitDataPikmin holds two capsules (radii 1.5 and 1.75 on its nodes 8 and 9), but the probe's contacts (38 ticks of
// seven recordings, swept hitboxes) fit one vertical capsule of radius 2.75 from its place up 4 instead (all but one tick agree; radii 2.6..2.9 and heights 4..6 fit), so that is used; a clinging one hangs on its victim's
// hurt part (the model constraint, claim brawl.pikmin.cling-draw). A Pikmin takes an opponent's hit only in the statuses where it is out on its own: thrown (21) and clinging
// (23); in its queue, popping out or being held an opponent's hitbox goes through it (the probe's down smash and dash attack met the queue and left it alone, a forward smash
// killed one in flight, a down tilt one on the victim).
s32 brawl_pikmin_hurt_area(const World *w, const Entity *a, Vec3 c0[2], Vec3 c1[2], f32 r[2])
{
    const BrawlArtExt *x = brawl_cart(a);
    if (x->code != BRAWL_ARTC_PIKMIN || x->remove || x->fresh || (x->status != 21 && x->status != 23)) return 0;
    Vec3 base = a->posture.pos;
    if (x->status == 23 && !brawl_pikmin_hit_pos(w, a, 0, v3(0.0F, 0.0F, 0.0F), &base)) base = a->posture.pos;
    c0[0] = base;
    c1[0] = v3(base.x, base.y + 4.0F, base.z);
    r[0] = 2.75F;
    return 1;
}

// ref: m113:1a918 (whether a hit hurts it): not while dying, gone or lost (30, 31, 44), not from the flower attribute (14), and not a Pikmin's own element:
// red (colour 0) fire (5), yellow (1) electric (3), blue (2) water (18)
static bool pk_hurts(const BrawlArtExt *x, u32 element)
{
    if (x->status == 30 || x->status == 31 || x->status == 44) return false;
    element &= 31u;
    if (element == 14) return false;
    if (x->pk_color == 0 && element == 5) return false;
    if (x->pk_color == 1 && element == 3) return false;
    if (x->pk_color == 2 && element == 18) return false;
    return true;
}

// ref: m113:191a4 (the damage handler of wnPikminPikmin; its argument holds the damage, the knockback and the hit's angle and side): the damage comes off its hit
// points (LA-Basic 6, IC 24009) and at none it dies (30). Otherwise a clinging Pikmin (23) is let go (24) by a draw of damage / IC 24006 and else hurt (49); any other
// is hurt (49) at once: RA-Basic 0 = knockback x IC 4055 frames, a hitstop of calcHitStopFrame(damage, 0.3846154, 5, 1, 30), and the launch is knockback x IC 4054
// along the angle (361: IC 4030) away from the attacker, a vector braked by 0.05 a tick on its own energy (the probe's trace: unit 5 on, no gravity while hurt).
void brawl_pikmin_hit(World *w, Entity *a, f32 damage, f32 kb, s32 angle, f32 lr, u32 element)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->code != BRAWL_ARTC_PIKMIN || !d || !pk_hurts(x, element) || !(damage > 0.0F)) return;
    LAI(x, 6) -= (s32)damage;
    if (LAI(x, 6) <= 0) {
        brawl_art_change_status(w, a, 30);
        return;
    }
    bool launch = false;
    if (x->status == 23 && x->pk_latch != w->tick + 1) {   // (a latch and a hit in one tick: the hit is the thrown one's, it never clung; the probe's forward tilt)
        Entity *o = article_owner(w, a);
        if (brawl_randf(w, o ? o : a, "pikmin_let_go") < damage / (f32)brawl_pk_i(d, 24006)) {
            brawl_art_change_status(w, a, 24);
            launch = true;
        }
    }
    if (!launch) {
        brawl_art_change_status(w, a, 49);
        x->ra_int[0] = (s32)(kb * brawl_pk_f(d, 4055));
        f32 hs = damage * 0.3846154F + 5.0F;
        x->hitlag = (s16)(hs > 30.0F ? 30 : (s32)hs);
        launch = true;
    }
    if (launch) {
        f32 ang = (angle == 361 ? brawl_pk_f(d, 4030) : (f32)angle) * 0.017453292F, s, c;
        brawl_sincos_rad(ang, &s, &c);
        f32 e3 = kb * brawl_pk_f(d, 4054);
        x->pk_wind[0] = -lr * (e3 * c);
        x->pk_wind[1] = e3 * s;
        x->en_on |= 16u;
        x->speed[0] = x->pk_wind[0];   // (the trace's vel shows it at once)
        x->speed[1] = x->pk_wind[1];
    }
}
