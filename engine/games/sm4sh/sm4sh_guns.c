// sm4sh_guns.c — Bayonetta's Bullet Arts on her jabs and her After Burner Kick's uses in the air: what the game's own code does around
// her scripts (none of it is in her MSC).
//
// Bullet Arts (claims sm4sh.bayonetta.jab-guns, sm4sh.bayonetta.bullet-arts-moves): a move's game script arms her guns on its first frames
// (unk_1B41048C(gun, .., shots, near round, _, tail, ..), more with unk_F7B97AC1(gun, .., shots)), may name a frame duration for after its hold
// (unk_B2E91D0C) and raises flags 0x20000085 .. 0x20000087 on its hold frame (Attack11's 19, AttackS3's 27, AttackS4's 21, AttackAirB's 24 ...).
// There, with the attack button held (for a jab, held since the jab began), the motion stops (put on the frame + 0.001 when the advance came
// from between two frames) and the guns fire: each every 7 ticks from the hold's first tick (the second-armed 3 ticks after the others), a
// shot's boxes live one tick, each gun up to its shot count while the button stays held, and the motion goes on 7 + tail ticks after the last
// shot (the jabs' and tilts' 12, the smashes' and aerials' 7). A shot is a capsule 75 long from the muzzle (box 7: 0.5 %, no knockback); from
// the fourth round (the second-armed gun's fourth shot) a 4-long box 6 with knockback joins it. In the air the hold lasts to the landing.
// Recorded: the jabs (sp_bayonetta_jab_hold, _jab_hold_rel, _jab2_hold, _jab3_hold, _jab_hold_fox, _jab_hold_near: S4-BAYO) and the tilts,
// smashes and forward / back airs (sp_bayonetta_bat_*: S4-BAYO2). The muzzles are the game's table (kMuzzles: round numbers from her place,
// not her gun joints). Each shot also places the muzzle flash on the gun and plays the shot's sound, as the game's effect and sound logs show.
// Not ported: the neutral and up airs' spinning shots, the dash attack, the forward tilt's and forward air's follow-ups, the specials' guns
// (divergence sm4sh.bayonetta.bullet-arts-other).
//
// Also here: the share of her suit through her smash attacks (sm4sh_weave_share; claim sm4sh.bayonetta.weave-suit), the expression command's
// state kept in Sm4shExt.weave_* by sm4sh_game.c.
//
// After Burner Kick in the air (claim sm4sh.bayonetta.afterburner-air-use): her side special's own check (msc script_2252) refuses the air kick
// while instance flag 0x2000007A is up and int 0x10000084 is 0; her MSC lowers them (the landings, the ledge, the damage statuses:
// sm4sh_msc_sys.c bayonetta_air_reset) but never raises them. Raised here as the game does: the flag with each air kick (0x15E, 0x15F), int
// 0x10000084 to 60 when the first one connects, back to 0 as a second begins. sp_bayonetta_s_air_twice: the second and third kicks refused
// (the flag 1 at 440); _s_air_hit: the first connects, the second begins at 441 out of its end (int 0x3C), the third is refused at 480;
// _s_air_jump: the double jump gives no kick back.
// The same check refuses the kick in the jump's first ticks: in Jump (0xB), CliffJump2 (0x79) and status 0xCA while int 0x10000086 is above 0,
// which the game's code sets to 3 as the jump begins and lowers by one a tick (the MSC only reads it). sp_bayonetta_s_air_hit: B forward on the
// jump's first tick, the int read 3, 2, 1 in Jump's mains at 394 .. 396, 0 at 397 and the kick then (claim sm4sh.bayonetta.afterburner-takeoff).
#include <string.h>

#include "sm4sh_hit.h"
#include "sm4sh_msc_fx.h"
#include "sm4sh_status.h"
#include "sm4sh_sound.h"

enum {
    OP_GUN_ARM = 0x1B41048Cu, OP_GUN_ARM2 = 0xF7B97AC1u, OP_GUN_RATE = 0xB2E91D0Cu, OP_ON_FLAG = 0x661B30DAu,
    HOLD_FLAG = 0x20000085u,
    SHOT_EVERY = 7, SHOT_SECOND = 3, CLOSE_ROUND = 3, GUNS = 4,
    BOX_FAR = 7, BOX_NEAR = 6, BOX_FAR2 = 5, BOX_NEAR2 = 4, BOX_GROUP = 1,
    ST_ABK_U = 0x15E, ST_ABK_D = 0x15F,
    FX_MUZZLE = 0x03380003u, SE_SHOT_FIRST = 0x0C910027u, SE_SHOT = 0x0C910028u, JOINT_LHAVE = 24, JOINT_GUN1 = 1000,
    ABK_FLAG = 0x2000007Au, ABK_COUNT = 0x10000083u, ABK_AGAIN = 0x10000084u, ABK_AGAIN_FRAMES = 60,
    ABK_TAKEOFF = 0x10000086u, ABK_TAKEOFF_FRAMES = 3, ST_CLIFF_JUMP2 = 0x79, ST_JUMP_CA = 0xCA,
};

// A muzzle: the motion, the gun the command named, its place from her (forward, up), the far shot's reach (forward, up: the 75-long capsule's
// end from its start), the near shot's (4 long) and the boxes' angle. The game's own table (native code: the recorded boxes are on joint 0 at
// these round numbers to the probe's 1e-4, the reaches rounded to 0.1, not her gun joints' places); rows by recording: the jabs (S4-BAYO),
// the tilts, smashes and forward / back airs (S4-BAYO2, tests/sm4sh/sp_bayonetta_bat_*: their first shots' boxes). The near reaches unseen
// for the jabs are the far's direction x 4 rounded to 0.1, as every recorded one is.
typedef struct Muzzle { s16 motion; u8 gun; s16 angle; f32 fwd, up, fx, fy, nx, ny; } Muzzle;
static const Muzzle kMuzzles[] = {
    { S4M_ATTACK11, 0, 361, 9.0F, 11.0F, 75.0F, 0.0F, 4.0F, 0.0F },
    { S4M_ATTACK12, 0, 361, 8.0F, 10.5F, 75.0F, 0.0F, 4.0F, 0.0F },
    { S4M_ATTACK13, 1, 361, 2.0F, 11.0F, 75.0F, 0.0F, 4.0F, 0.0F },
    { S4M_ATTACK13, 0, 38, -4.0F, 19.2F, -59.1F, 46.2F, -3.2F, 2.5F },   // (142 degrees from forward: behind her, up; sp_bayonetta_jab3_hold 427 ..)
    { S4M_ATTACK_S3, 3, 4, 12.0F, 14.0F, 74.8F, 5.2F, 4.0F, 0.3F },      // (sp_bayonetta_bat_ftilt 393 ..)
    { S4M_ATTACK_HI3, 1, 90, -2.0F, 22.0F, 0.0F, 75.0F, 0.0F, 4.0F },    // (_utilt 391 ..)
    { S4M_ATTACK_LW3, 2, 361, -3.0F, 2.5F, -75.0F, 0.0F, -4.0F, 0.0F },  // (_dtilt 399 ..: the three guns, two shots a tick)
    { S4M_ATTACK_LW3, 3, 361, 8.0F, 2.5F, 75.0F, 0.0F, 4.0F, 0.0F },     // (its second-armed gun: 3 ticks after the others, 402 ..)
    { S4M_ATTACK_LW3, 0, 361, 8.0F, 4.5F, 75.0F, 0.0F, 4.0F, 0.0F },
    { S4M_ATTACK_S4, 1, 361, 10.0F, 9.5F, 75.0F, 0.0F, 4.0F, 0.0F },     // (_fsmash 461 .., after the charge)
    { S4M_ATTACK_HI4, 1, 80, 1.0F, 25.0F, 13.0F, 73.9F, 0.7F, 3.9F },    // (_usmash 464 ..)
    { S4M_ATTACK_HI4, 0, 361, 1.0F, 15.0F, 75.0F, 0.0F, 4.0F, 0.0F },
    { S4M_ATTACK_LW4, 2, 98, 0.0F, 1.0F, -10.4F, 74.3F, -0.6F, 4.0F },   // (_dsmash 467 ..)
    { S4M_ATTACK_LW4, 3, 82, 2.5F, 1.0F, 10.4F, 74.3F, 0.6F, 4.0F },
    { S4M_ATTACK_AIR_F, 0, 361, 9.0F, 13.2F, 75.0F, 0.0F, 4.0F, 0.0F },  // (_fair 396 .., to the landing)
    { S4M_ATTACK_AIR_B, 2, 12, -13.0F, 14.0F, -73.4F, 15.6F, -3.9F, 0.8F },   // (_bair 400 ..)
};

static bool is_bayonetta(World *w, const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_SM4SH && !strcmp(sm4sh_char(w, (Entity *)e)->base.name, "bayonetta");
}

static const Muzzle *muzzle(s32 motion, u32 gun)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMuzzles); i++)
        if (kMuzzles[i].motion == motion && kMuzzles[i].gun == gun) return &kMuzzles[i];
    return NULL;
}

static const u8 kBoxes[4] = { BOX_FAR, BOX_NEAR, BOX_FAR2, BOX_NEAR2 };

static void boxes_off(Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    for (u32 i = 0; i < 4; i++)
        if (x->bat_boxes >> i & 1) e->hit.hb[kBoxes[i]].state = SM_HB_OFF;
    x->bat_boxes = 0;
}

static void reset(Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    boxes_off(e);
    x->bat_guns = 0, x->bat_rounds = 0;
    memset(x->bat_order, 0, sizeof x->bat_order), memset(x->bat_left, 0, sizeof x->bat_left);
    x->bat_rate = 1.0F, x->bat_t0 = 0, x->bat_last = 0, x->bat_after = SHOT_EVERY;   // (bat_clk is the step's own: sm4sh_guns_after_script)
}

// One shot's box (the recorded slot: 0.5 %, the muzzle's angle, size 2.5, effect 36, no hitlag, SDI or trip, both situations, hit sound 66)
static void shot_box(World *w, Entity *e, u32 id, const Muzzle *m, f32 rx, f32 ry, f32 kbg, f32 bkb)
{
    Sm4shExt *x = sm4sh_ext(e);
    Hits *h = &e->hit;
    h->hb[id].state = SM_HB_OFF;
    hitbox_activate(h, id, BOX_GROUP);
    Hitbox *hb = &h->hb[id];
    hb->bone = S4_BONE_TOP;
    x->hb_joint[id] = 0, x->hb_tick[id] = w->tick, x->hb_delay[id] = 0;
    hb->game = 1u << S4_HB_LR_SHIFT;
    hb->damage = 0.5F;
    hb->angle = m->angle;
    hb->kbg = kbg, hb->wkb = 0.0F, hb->bkb = bkb;
    hb->radius = 2.5F;
    hb->offset = v3(0.0F, m->up, m->fwd);   // (joint 0's axes: z forward, y up)
    hb->offset2 = v3(0.0F, m->up + ry, m->fwd + rx);
    hb->shape = SM_SHAPE_CAPSULE;
    hb->element = 36;
    hb->trip = 0.0F, hb->hitlag_mul = 0.0F, hb->sdi_mul = 0.0F, hb->shield_damage = 0.0F;
    sm4sh_sound_hitbox(hb, 0, 66);
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
    hb->rehit = 0;
    hitbox_clear_records(hb);
    hb->move = x->motion;
    hb->instance = x->attack_instance;
    for (u32 i = 0; i < 4; i++)
        if (kBoxes[i] == id) x->bat_boxes |= (u8)(1u << i);
}

// The gun that fires 3 ticks after the others and counts the rounds: the second-armed of two or more (Attack13's gun 0, the up smash's gun 0,
// the down smash's and the down tilt's gun 3: their muzzle flashes, sp_bayonetta_jab3_hold, _bat_usmash, _bat_dsmash, _bat_dtilt 399 / 402,
// whose third-armed gun 0 fires with the first), else the one
static u32 last_gun(const Sm4shExt *x) { return (x->bat_guns & 2) ? 1u : 0u; }

// A shot of the gun armed k-th. Two shots on one tick (her down tilt's foot guns) take boxes 5 / 4 and 7 / 6, the game's 7 / 6 and 9 / 8:
// the engine has 8 (divergence sm4sh.bayonetta.bullet-arts-other).
static void fire(World *w, Entity *e, u32 k, bool second)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Muzzle *m = muzzle(x->motion, x->bat_order[k]);
    if (!m || !x->bat_left[k]) return;
    x->bat_left[k]--;
    if (k == last_gun(x) && x->bat_rounds < 255) x->bat_rounds++;   // (the second-armed gun, or the one, counts the rounds)
    if (x->bat_rounds > CLOSE_ROUND) shot_box(w, e, second ? BOX_NEAR2 : BOX_NEAR, m, m->nx, m->ny, 100.0F, 10.0F);
    shot_box(w, e, second ? BOX_FAR2 : BOX_FAR, m, m->fx, m->fy, 0.0F, 0.0F);
    // the muzzle flash on the gun (effect 0x03380003): gun 0 on LHaveN 0.6 up and 2 along its z, gun 1 on the extra joint 1000 2.5 along it, the
    // foot guns 2 and 3 on joints 6 and 10, 1 along x and 0.7 up, turned (180, -90, 0) and (0, 90, 0); and on the first-armed gun the shot's
    // sound (0x0C910027 the hold's first, 0x0C910028 the others): the game's effect and sound logs of sp_bayonetta_jab_hold, _jab3_hold and
    // _bat_dtilt / _dsmash / _ftilt
    {
        static const struct { s16 joint; f32 pos[3], rot[3]; } kFlash[4] = {
            { JOINT_LHAVE, { 0.0F, 0.6F, 2.0F }, { 0.0F, 0.0F, 0.0F } }, { JOINT_GUN1, { 0.0F, 0.6F, 2.5F }, { 0.0F, 0.0F, 0.0F } },
            { 6, { 1.0F, 0.7F, 0.0F }, { 180.0F, -90.0F, 0.0F } }, { 10, { 1.0F, 0.7F, 0.0F }, { 0.0F, 90.0F, 0.0F } },
        };
        const u32 g = m->gun & 3u;
        u32 ev[12];
        memset(ev, 0, sizeof ev);
        const f32 size = 1.0F;
        ev[0] = S4CODE_PLACE, ev[1] = FX_MUZZLE, ev[2] = (u32)kFlash[g].joint;
        memcpy(&ev[3], kFlash[g].pos, sizeof kFlash[g].pos);
        memcpy(&ev[6], kFlash[g].rot, sizeof kFlash[g].rot);
        memcpy(&ev[9], &size, sizeof size);
        sim_emit(w, e, S4_EV_CODE_FX, ev, 12);
    }
    if (k == 0) sm4sh_sound_play(w, e, x->bat_last ? SE_SHOT : SE_SHOT_FIRST, 0, 0);
    x->bat_last = w->tick;
}

// The shots of the hold's t-th tick (0 its first): each gun every 7 ticks, the second-armed 3 ticks after the others (last_gun)
static void tick_shots(World *w, Entity *e, u32 t)
{
    Sm4shExt *x = sm4sh_ext(e);
    u32 due[GUNS], n = 0;
    for (u32 k = 0; k < GUNS; k++) {
        if (!(x->bat_guns >> k & 1) || !x->bat_left[k]) continue;
        const u32 off = k == 1 ? SHOT_SECOND : 0u;
        if (t >= off && (t - off) % SHOT_EVERY == 0) due[n++] = k;
    }
    // (two on one tick: the first-armed on the lower boxes, so the boxes' order is the game's 7, 9 / 6, 8)
    for (u32 i = 0; i < n; i++) fire(w, e, due[i], n > 1 && i == 0);
}

bool sm4sh_guns_cmd(World *w, Entity *e, ScriptThread *th, u32 opcode, const u32 *a, u32 n)
{
    if (opcode != OP_GUN_ARM && opcode != OP_GUN_ARM2 && opcode != OP_GUN_RATE && opcode != OP_ON_FLAG) return false;
    if (!is_bayonetta(w, e)) return false;
    Sm4shExt *x = sm4sh_ext(e);
    const u32 p0 = n > 2 ? a[2] : 0;
    if (opcode == OP_GUN_ARM || opcode == OP_GUN_ARM2) {
        if (opcode == OP_GUN_ARM) reset(e);
        u32 k = 0;
        while (k < GUNS && (x->bat_guns >> k & 1)) k++;
        if (k == GUNS) return true;
        x->bat_guns |= (u8)(1u << k);
        x->bat_order[k] = (u8)p0;
        const u32 shots = n > 6 ? a[6] : 0;   // (the fifth argument of either)
        x->bat_left[k] = (u8)(shots < 255 ? shots : 255);
        // (the first command's eighth argument: the hold goes on 7 + it ticks past the last shot, the jabs' and tilts' 5 -> 12, the smashes'
        // and aerials' 0 -> 7: sp_bayonetta_bat_fsmash 524 -> 531, _usmash 530 -> 537, _ftilt 456 -> 468)
        if (opcode == OP_GUN_ARM) x->bat_after = (u8)(SHOT_EVERY + (n > 9 && a[9] < 64 ? a[9] : 0));
        return true;
    }
    if (opcode == OP_GUN_RATE) {
        f32 r;
        memcpy(&r, &p0, sizeof r);
        x->bat_rate = r > 0.0F ? 1.0F / r : 1.0F;   // (a frame duration: AttackS3's 0.85 goes on at 1.176 a tick, sp_bayonetta_bat_ftilt 468)
        return true;
    }
    // ON_FLAG(0x20000085): the hold frame of a move the guns are armed for and whose muzzles are known (the table above)
    if (p0 != HOLD_FLAG || !x->bat_guns || th != &e->scripts[0] || !muzzle(x->motion, x->bat_order[0])) return false;
    // (the motion is put on the flag's frame + 0.001 when this advance passed it from between two frames: the jabs' 18.25 -> 19.001, the
    // forward tilt's 26.667 -> 27.001; from a whole frame it stays where the advance took it: the up tilt's 29 -> 30.25, the down tilt's
    // 27 -> 28.25, the smashes' and aerials' whole frames; sp_bayonetta_bat_*)
    const bool snap = x->prev_frame != (f32)(s32)x->prev_frame;
    const f32 f1 = snap ? (f32)((s32)x->prev_frame + 1) + 0.001F : x->frame;
    // (and the rate the motion goes on at after the hold: unk_B2E91D0C's (a frame duration) for a put motion, the jabs' 1 and the forward tilt's
    // 1 / 0.85; one left where it was keeps its speed: the down tilt's 1.25 under its unk_B2E91D0C(1), sp_bayonetta_bat_dtilt 477, the up tilt's
    // 1.25, the smashes' 1. Four moves agree with this reading; what the game's code tests is not read)
    if (!snap) x->bat_rate = x->frame_speed;
    // (the rest of this step runs at the put frame: Attack12's window on frame 18 waits for 18, sp_bayonetta_jab3_hold 409)
    x->bat_clk = x->frame - f1;
    th->clock_off += x->bat_clk;
    x->frame = f1;
    if (x->bat_clk != 0.0F) {   // (the root's step to the put frame)
        const Vec3 t = sm4sh_trans_at(w, e, x->motion, f1);
        x->trans_delta = v3_add(x->trans_delta, v3_sub(t, x->trans));
        x->trans = t;
    }
    // (the button held since the move began: a jab's let-go flag of the series; the other moves the button now)
    const bool held = (x->pad.button & 0x1) != 0 && !(x->status == S4ST_ATTACK && sm4sh_sflag(x, 0x19));
    if (!held) {
        x->frame_speed_next = x->bat_rate;
        x->bat_guns = 0;
        return false;
    }
    x->frame_speed_next = 0.0F;
    x->bat_t0 = w->tick + 1u;
    x->bat_stepped = w->tick;
    tick_shots(w, e, 0);
    return false;
}

void sm4sh_guns_step(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER) return;
    Sm4shExt *x = sm4sh_ext(e);
    if (x->bat_stepped == w->tick && x->bat_t0) return;   // (once a tick)
    if (x->bat_boxes) boxes_off(e);
    if ((x->status == ST_ABK_U || x->status == ST_ABK_D) && x->inflicted && is_bayonetta(w, e) && sm4sh_work_int(w, e, ABK_COUNT) == 1 &&
        sm4sh_work_int(w, e, ABK_AGAIN) == 0)
        sm4sh_work_int_set(w, e, ABK_AGAIN, ABK_AGAIN_FRAMES);
    if (!x->bat_t0 || !x->bat_guns) return;
    x->bat_stepped = w->tick;
    if (!(x->pad.button & 0x1)) memset(x->bat_left, 0, sizeof x->bat_left);   // (let go: no more shots)
    tick_shots(w, e, w->tick - (x->bat_t0 - 1u));
    bool left = false;
    for (u32 k = 0; k < GUNS; k++) left = left || x->bat_left[k];
    if (!left && w->tick >= x->bat_last + x->bat_after) {   // the hold's end: the motion goes on this tick
        x->frame_speed = x->frame_speed_next = x->bat_rate;
        x->bat_guns = 0;
    } else {
        x->frame_speed = x->frame_speed_next = 0.0F;
    }
}

void sm4sh_guns_after_script(Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->bat_clk == 0.0F) return;
    e->scripts[0].clock_off -= x->bat_clk;
    x->bat_clk = 0.0F;
}

bool sm4sh_guns_used(const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && sm4sh_cext(e)->bat_t0 != 0;
}

// Each tick before the mains: the takeoff's count down (above)
void sm4sh_guns_tick(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || !is_bayonetta(w, e)) return;
    const s32 n = sm4sh_work_int(w, e, ABK_TAKEOFF);
    if (n > 0) sm4sh_work_int_set(w, e, ABK_TAKEOFF, n - 1);
}

void sm4sh_guns_status_change(World *w, Entity *e, s32 old, s32 status)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->bat_guns || x->bat_t0 || x->bat_boxes) reset(e);
    if ((status == S4ST_JUMP || status == ST_CLIFF_JUMP2 || status == ST_JUMP_CA) && is_bayonetta(w, e))
        sm4sh_work_int_set(w, e, ABK_TAKEOFF, ABK_TAKEOFF_FRAMES);
    // (the air kick begins as SpecialS in the air, whose pre goes on to 0x15E or 0x15F: counted there, after the own check let it)
    (void)old;
    if (is_bayonetta(w, e) && status == sm4sh_char(w, e)->msc_first + 1 && e->situation == SM_AIR) {
        if (sm4sh_work_flag(w, e, ABK_FLAG) && sm4sh_work_int(w, e, ABK_AGAIN) > 0) sm4sh_work_int_set(w, e, ABK_AGAIN, 0);
        sm4sh_work_int_set(w, e, ABK_COUNT, sm4sh_work_int(w, e, ABK_COUNT) + 1);
        sm4sh_work_flag_set(w, e, ABK_FLAG, true);
    }
}

f32 sm4sh_weave_share(const World *w, const Entity *e)
{
    const Sm4shExt *x = sm4sh_ext((Entity *)e);
    if (!x->weave_t0) return 1.0F;
    const f32 to = (f32)x->weave_to, t = (f32)(w->tick + 1u - x->weave_t0) / (f32)(x->weave_len ? x->weave_len : 1);
    return t >= 1.0F ? to : t <= 0.0F ? x->weave_from : x->weave_from + (to - x->weave_from) * t;
}
