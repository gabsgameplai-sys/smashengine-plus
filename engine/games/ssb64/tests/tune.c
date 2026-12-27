// tune.c — lab-mode commits to SSB64's fighter attributes, hitbox values, throws and weapons (ssb64_tune.c).
//
//   ssb64_tune [ROM]
//
// Without game data (always run):
//   1. a commit is refused until the key spaces are registered, for an index that is not tunable, a NaN, a weapon kind the
//      engine does not have, a slot the space does not take; floats clamp, counts are whole numbers, the walk's divisors
//      stay at least 1;
//   2. every tunable has a name that maps back to it, and an attribute / move pack round-trips through its text form;
//   3. the owner names are the fighters'.
// With the ROM (SKIPs the rest without it), Mario against Fox on Dream Land:
//   4. an attribute commit changes the read on its tick (Mario walks farther), the data block is never written, a commit
//      for Fox does not reach Mario;
//   5. a rollback across the commit: restoring a snapshot from before it undoes it (the baseline's checksum), replaying with
//      it again reproduces the committed run's checksum, and restoring one taken after it keeps it;
//   6. a hitbox event's damage commit changes the jab's hit on Fox; an event that is not the jab's does not;
//   7. a pack with the same value gives the committed run's result, and an edit goes over the pack;
//   8. a throw's FTThrowHitDesc and a weapon made after the commit carry the committed values;
//   9. the recorder (on) changes nothing the sim does, and lists what was read with names and owners.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_imagepath.h"
#include "sm_pack.h"
#include "sm_param.h"
#include "sm_sim.h"
#include "ssb64_game.h"
#include "ssb64_stage.h"
#include "ssb64_tune.h"
#include "ssb64_weapon.h"
#include "gen/ssb64_motion_names.h"

static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

#define K_ATTR(off) SM_PK(SM_PK_SSB64_ATTR, off)
enum { OFF_WALK_SPEED = 0x20, OFF_WALK_LEN = 0x04, OFF_WEIGHT = 0x68, OFF_JUMPS = 0x64, OFF_SHADOW = 0x7C, OFF_METAL = 0x88, OFF_DAMAGE_COLL = 0x104,
       OFF_SIZE = 0x00 };
enum { MARIO = 0, FOX = 1 };

static void no_data(void)
{
    printf("validation (no game data)\n");
    static ParamState p;
    f32 got = 0;
    check(sm_param_commit(&p, K_ATTR(OFF_WALK_SPEED), MARIO, 2.0F) == SM_PC_BAD_SYM, "before registering: refused");
    ssb64_tune_register();
    ssb64_tune_register();
    check(sm_param_commit(&p, K_ATTR(OFF_WALK_SPEED), MARIO, 2.0F) == SM_PC_OK, "after registering (twice): accepted");
    check(sm_param_commit(&p, K_ATTR(OFF_SHADOW), MARIO, 2.0F) == SM_PC_BAD_SYM, "the shadow size (cosmetic) is refused");
    check(sm_param_commit(&p, K_ATTR(OFF_METAL), MARIO, 1.0F) == SM_PC_BAD_SYM, "the metallic flag is refused");
    check(sm_param_commit(&p, K_ATTR(OFF_DAMAGE_COLL), MARIO, 1.0F) == SM_PC_BAD_SYM, "a damage collision word is refused");
    check(sm_param_commit(&p, K_ATTR(0x7FF), MARIO, 1.0F) == SM_PC_BAD_SYM, "an offset past the block is refused");
    check(sm_param_commit(&p, K_ATTR(OFF_WALK_SPEED), MARIO, NAN) == SM_PC_BAD_VALUE, "NaN is refused");
    check(sm_param_commit(&p, K_ATTR(OFF_WALK_SPEED), MARIO, INFINITY) == SM_PC_BAD_VALUE, "infinity is refused");
    sm_param_commit(&p, K_ATTR(OFF_WALK_SPEED), MARIO, 5000.0F);
    sm_param_committed(&p, K_ATTR(OFF_WALK_SPEED), MARIO, &got);
    check(got == 1000.0F, "a float clamps to +1000");
    sm_param_commit(&p, K_ATTR(OFF_WALK_LEN), MARIO, 0.0F);
    sm_param_committed(&p, K_ATTR(OFF_WALK_LEN), MARIO, &got);
    check(got == 1.0F, "a walk animation length (a divisor) stays at least 1");
    sm_param_commit(&p, K_ATTR(OFF_JUMPS), MARIO, 3.4F);
    sm_param_committed(&p, K_ATTR(OFF_JUMPS), MARIO, &got);
    check(got == 3.0F, "the jump count is a whole number");
    sm_param_commit(&p, K_ATTR(OFF_JUMPS), MARIO, 99.0F);
    sm_param_committed(&p, K_ATTR(OFF_JUMPS), MARIO, &got);
    check(got == 16.0F, "...and clamps to 16");
    sm_param_commit(&p, K_ATTR(OFF_WEIGHT), MARIO, -5.0F);
    sm_param_committed(&p, K_ATTR(OFF_WEIGHT), MARIO, &got);
    check(got == 1.0F, "a weight stays at least 1 (it divides)");

    const u32 ev = SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_FILE(0x1C40, SSB64_MV_DAMAGE));
    check(sm_param_commit(&p, ev, MARIO, 12.4F) == SM_PC_OK, "a hitbox damage commit is accepted");
    sm_param_committed(&p, ev, MARIO, &got);
    check(got == 12.0F, "...as a whole number");
    sm_param_commit(&p, ev, MARIO, 9999.0F);
    sm_param_committed(&p, ev, MARIO, &got);
    check(got == 255.0F, "damage clamps to its 8 bits");
    check(sm_param_commit(&p, SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_FILE(0x1C40, 14)), MARIO, 1.0F) == SM_PC_BAD_SYM, "an unused slot is refused");
    check(sm_param_commit(&p, SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_FILE(0x1C40, SSB64_MV_X1)), MARIO, 1.0F) == SM_PC_BAD_SYM,
          "a weapon-only slot on a file event is refused");
    check(sm_param_commit(&p, SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_WEAPON(SSB64_WP_FIREBALL, SSB64_MV_DAMAGE)), MARIO, 20.0F) == SM_PC_OK, "a weapon commit is accepted");
    check(sm_param_commit(&p, SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_WEAPON(0x1F, SSB64_MV_DAMAGE)), MARIO, 20.0F) == SM_PC_BAD_SYM, "a weapon kind the engine lacks is refused");
    check(sm_param_commit(&p, SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_WEAPON(SSB64_WP_FIREBALL, SSB64_MV_TH_DAMAGE)), MARIO, 1.0F) == SM_PC_BAD_SYM,
          "a throw slot on a weapon is refused");
    check(sm_param_commit(&p, SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_FILE(0x1C40, SSB64_MV_TH_KBB)), MARIO, 30.0F) == SM_PC_OK, "a throw slot on a file offset is accepted");
    check(sm_param_commit(&p, SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_WP_FLAG | 0x4000u | 1u), MARIO, 1.0F) == SM_PC_BAD_SYM, "a weapon key with stray bits is refused");

    printf("names and packs\n");
    const SmParamKeySpace *ka = sm_param_keyspace(SM_PK_SSB64_ATTR), *km = sm_param_keyspace(SM_PK_SSB64_MOVE);
    check(ka && km, "both key spaces are registered");
    bool names_ok = true;
    for (u32 i = 0, n = ssb64_attr_tunable_count(); i < n; i++) {
        const char *nm;
        u32 off, back;
        u8 kind;
        bool sp;
        char full[96];
        if (!ssb64_attr_tunable(i, &nm, &off, &kind, &sp) || !ka->name(off, full, sizeof full) || !ka->index(full, &back) || back != off) names_ok = false;
        f32 probe = 1.0F;
        if (!ka->check(off, &probe)) names_ok = false;
    }
    check(names_ok, "every tunable attribute: named, name maps back, accepted by its checker");
    u32 nmoves = 0;
    bool move_names_ok = true;
    for (u32 slot = 0; slot < SSB64_MV_SLOTS; slot++) {
        u32 idx[2] = { SSB64_MOVE_FILE(0x2A8, slot), SSB64_MOVE_WEAPON(SSB64_WP_CHARGESHOT, slot) };
        for (int j = 0; j < 2; j++) {
            f32 probe = 1.0F;
            char nm[96];
            u32 back;
            if (!km->check(idx[j], &probe)) continue;
            nmoves++;
            if (!km->name(idx[j], nm, sizeof nm) || !km->index(nm, &back) || back != idx[j]) move_names_ok = false;
        }
    }
    check(move_names_ok && nmoves > 15, "every move slot: named, name maps back");
    u32 own = 99;
    char ow[32];
    check(ka->owner_index("fox", &own) && own == FOX && ka->owner_name(own, ow, sizeof ow) && !strcmp(ow, "fox"), "owners are the fighters' names");
    check(!ka->owner_index("falco", &own), "an owner of another game is refused");

    SmPack pk;
    memset(&pk, 0, sizeof pk);
    check(sm_pack_set(&pk, K_ATTR(OFF_WALK_SPEED), FOX, 1.5F) == SM_PC_OK, "a pack takes an attribute entry");
    check(sm_pack_set(&pk, ev, MARIO, 21.0F) == SM_PC_OK, "...a hitbox entry");
    check(sm_pack_set(&pk, SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_WEAPON(SSB64_WP_BLASTER, SSB64_MV_KBG)), FOX, 77.0F) == SM_PC_OK, "...a weapon entry");
    check(sm_pack_set(&pk, K_ATTR(OFF_SHADOW), FOX, 1.5F) == SM_PC_BAD_SYM, "...and not a cosmetic one");
    static char text[4096];
    size_t len = sm_pack_write(&pk, text, sizeof text);
    SmPack back;
    char err[128];
    check(len < sizeof text && sm_pack_parse(&back, text, len, err, sizeof err) == 0 && sm_pack_hash(&back) == sm_pack_hash(&pk) && back.n == 3,
          "the pack round-trips through its text");
    check(strstr(text, "ssb64.attr.walk_speed_mul@fox") && strstr(text, "ssb64.wp.") && strstr(text, "ssb64.move."), "the file uses the SSB64 names");
    sm_pack_free(&pk), sm_pack_free(&back);
}

// --- with the ROM ---

static Sim s_sim;
static MatchAssets *s_assets;

static Entity *fighter(Sim *s, s32 port)
{
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++)
        if (s->world.entities[i].kind == SM_KIND_FIGHTER && s->world.entities[i].fighter.port == port) return &s->world.entities[i];
    return NULL;
}

static void start(const SmPack *pack, bool recorder)
{
    sim_init(&s_sim, s_assets, 0, 2 + 16);
    SimSlot slots[2] = { { 0, 0 }, { 1, 1 } };
    sim_start_match(&s_sim, slots, 2);
    s_sim.pack = pack;
    sm_param_enable(recorder);
    if (recorder) sm_param_clear();
    for (int t = 0; t < 30; t++) sim_step_pads(&s_sim, (SmPad[2]){ { 0 } }, 2);   // settle on the floor
}

typedef struct Scn { bool walk; bool jab; } Scn;
static Scn s_scn;
static s32 s_commit_at = -1;
static u32 s_ckey, s_cowner;
static f32 s_cval;
static s32 s_t;   // the scenario's tick

static void play(s32 from, s32 to)
{
    for (s32 t = from; t < to; t++) {
        s_t = t;
        if (t == s_commit_at) sm_param_commit(&s_sim.world.params, s_ckey, s_cowner, s_cval);
        SmPad pads[2];
        memset(pads, 0, sizeof pads);
        if (s_scn.walk && t >= 3) pads[0].sx = 45;
        if (s_scn.jab && (t == 3 || t == 4)) pads[0].buttons = SM_PAD_A;
        sim_step_pads(&s_sim, pads, 2);
    }
}

static void place_for_jab(void)
{
    Entity *m = fighter(&s_sim, 0), *f = fighter(&s_sim, 1);
    f->posture.pos = m->posture.pos;
    f->posture.pos.x += 70.0F * (f32)m->posture.facing;
    f->posture.pos_prev = f->posture.pos;
    f->coll.floor_line = m->coll.floor_line;
    f->posture.facing = -m->posture.facing;
}

static f32 mario_x(void) { return fighter(&s_sim, 0)->posture.pos.x; }
static f32 fox_pct(void) { return fighter(&s_sim, 1)->fighter.percent; }

static u64 run_walk(s32 commit_at, u32 key, u32 owner, f32 v, const SmPack *pack, bool recorder)
{
    s_scn = (Scn){ .walk = true };
    start(pack, recorder);
    s_commit_at = commit_at, s_ckey = key, s_cowner = owner, s_cval = v;
    play(0, 90);
    return sim_checksum(&s_sim);
}

static u64 run_jab(s32 commit_at, u32 key, u32 owner, f32 v)
{
    s_scn = (Scn){ .jab = true };
    start(NULL, false);
    place_for_jab();
    s_commit_at = commit_at, s_ckey = key, s_cowner = owner, s_cval = v;
    play(0, 60);
    return sim_checksum(&s_sim);
}

static bool find_motion(const char *name, u32 *out)
{
    for (u32 i = 0; i < SSB64_COMMON_MOTIONS; i++)
        if (!strcmp(kSSB64CommonMotionNames[i], name)) return *out = i, true;
    return false;
}

static void with_rom(void)
{
    printf("Mario and Fox on Dream Land\n");
    static u8 snap0[SIM_STATE_MAX], snap10[SIM_STATE_MAX];

    // 4. a walk-speed commit
    u64 c0 = run_walk(-1, 0, 0, 0, NULL, false);
    const f32 x0 = mario_x();
    f32 ship = 0;
    {
        Entity *m = fighter(&s_sim, 0);
        ship = FTAttributes_walk_speed_mul(ssb64_attr_shipped(&s_sim.world, m));
        check(ssb64_attr_now(&s_sim.world, m) == ssb64_attr_shipped(&s_sim.world, m), "no commit: the sim reads the data block itself");
    }
    const u64 c1 = run_walk(5, K_ATTR(OFF_WALK_SPEED), MARIO, ship * 2.0F, NULL, false);
    const f32 x1 = mario_x();
    {
        Entity *m = fighter(&s_sim, 0), *f = fighter(&s_sim, 1);
        check(x1 > x0 + 20.0F, "a walk_speed_mul commit takes Mario farther");
        check(fabsf(FTAttributes_walk_speed_mul(ssb64_attr_now(&s_sim.world, m)) - ship * 2.0F) < 1e-4F, "the block the sim reads shows it");
        check(FTAttributes_walk_speed_mul(ssb64_attr_shipped(&s_sim.world, m)) == ship, "the data block is never written");
        check(FTAttributes_traction(ssb64_attr_now(&s_sim.world, m)) == FTAttributes_traction(ssb64_attr_shipped(&s_sim.world, m)), "every other field is the data's");
        check(ssb64_attr_now(&s_sim.world, f) == ssb64_attr_shipped(&s_sim.world, f), "Fox is untouched");
    }
    run_walk(5, K_ATTR(OFF_WALK_SPEED), FOX, ship * 2.0F, NULL, false);
    check(fabsf(mario_x() - x0) < 1e-6F, "a commit for Fox does not move Mario");
    run_walk(5, K_ATTR(OFF_WALK_SPEED), SM_PARAM_OWNER_ALL, ship * 2.0F, NULL, false);
    check(fabsf(mario_x() - x1) < 1e-6F, "an all-fighters commit reaches Mario the same");
    check(c1 != c0, "the committed run differs from the baseline");

    // 5. rollback across the commit
    s_scn = (Scn){ .walk = true };
    start(NULL, false);
    s_commit_at = 5, s_ckey = K_ATTR(OFF_WALK_SPEED), s_cowner = MARIO, s_cval = ship * 2.0F;
    sim_save(&s_sim, snap0);
    play(0, 10);
    sim_save(&s_sim, snap10);
    play(10, 90);
    check(sim_checksum(&s_sim) == c1, "straight through: the committed run again");
    sim_load(&s_sim, snap10);
    play(10, 90);
    check(sim_checksum(&s_sim) == c1, "restore after the commit, resim: the same bytes");
    sim_load(&s_sim, snap0);
    check(s_sim.world.params.n == 0, "restore before the commit: the table is empty again");
    s_commit_at = -1;
    play(0, 90);
    check(sim_checksum(&s_sim) == c0, "...and the resim without it is the baseline");
    sim_load(&s_sim, snap0);
    s_commit_at = 5;
    play(0, 90);
    check(sim_checksum(&s_sim) == c1, "...with the commit replayed: the committed bytes");

    // 7. a pack
    SmPack pk;
    memset(&pk, 0, sizeof pk);
    sm_pack_set(&pk, K_ATTR(OFF_WALK_SPEED), MARIO, ship * 2.0F);
    run_walk(-1, 0, 0, 0, &pk, false);
    const f32 xp = mario_x();
    run_walk(0, K_ATTR(OFF_WALK_SPEED), MARIO, ship * 2.0F, NULL, false);
    check(xp == mario_x() && xp > x0 + 20.0F, "a pack with the same value as a commit on tick 0: Mario ends exactly where it did");
    run_walk(5, K_ATTR(OFF_WALK_SPEED), MARIO, ship * 3.0F, &pk, false);
    check(mario_x() > x1 + 20.0F, "an edit goes over the pack");
    run_walk(-1, 0, 0, 0, NULL, false);
    check(sim_checksum(&s_sim) == c0, "without the pack the baseline is back");
    sm_pack_free(&pk);

    // 6. a hitbox event
    printf("hitboxes, throws, weapons\n");
    u32 jab_motion = 0;
    check(find_motion("Attack11", &jab_motion), "found Attack11");
    start(NULL, false);
    Ssb64MoveBox boxes[16];
    Entity *mario = fighter(&s_sim, 0);
    u32 nb = ssb64_move_boxes(&s_sim.world, mario, jab_motion, boxes, 16);
    u32 hb_off = 0;
    for (u32 b = 0; b < nb; b++)
        if ((boxes[b].op == 3 || boxes[b].op == 4) && boxes[b].has[SSB64_MV_DAMAGE]) {
            hb_off = boxes[b].off;
            break;
        }
    check(nb > 0 && hb_off != 0, "the jab's script lists a hitbox event with a file offset");
    s32 jab_dmg = 0;
    for (u32 b = 0; b < nb; b++)
        if (boxes[b].off == hb_off) jab_dmg = boxes[b].base[SSB64_MV_DAMAGE];
    check(jab_dmg > 0 && jab_dmg < 20, "...and its shipped damage reads as a small whole number");
    const u64 j0 = run_jab(-1, 0, 0, 0);
    const f32 p0 = fox_pct(), fx0 = fighter(&s_sim, 1)->posture.pos.x;
    check(p0 > 0.0F, "baseline: the jab hits Fox");
    // the jab's events: committing damage on each, the one that makes the hit changes Fox's percent
    u32 hit_off = 0;
    for (u32 b = 0; b < nb; b++) {
        if (!boxes[b].has[SSB64_MV_DAMAGE]) continue;
        run_jab(1, SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_FILE(boxes[b].off, SSB64_MV_DAMAGE)), MARIO, 60.0F);
        if (fox_pct() > p0 + 20.0F) hit_off = boxes[b].off;
    }
    check(hit_off != 0, "a damage commit on the jab's hitbox event: Fox takes the committed damage");
    hb_off = hit_off;
    const u32 dmg_key = SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_FILE(hb_off, SSB64_MV_DAMAGE));
    run_jab(1, SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_FILE(hb_off + 4000, SSB64_MV_DAMAGE)), MARIO, 60.0F);
    check(fox_pct() == p0 && fighter(&s_sim, 1)->posture.pos.x == fx0, "a commit for another event: Fox ends as in the baseline");
    run_jab(1, dmg_key, FOX, 60.0F);
    check(fox_pct() == p0 && fighter(&s_sim, 1)->posture.pos.x == fx0, "a commit for Fox's owner: Fox ends as in the baseline");
    run_jab(1, SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_FILE(hb_off, SSB64_MV_KBB)), MARIO, 1000.0F);
    check(fighter(&s_sim, 1)->fighter.percent == p0, "a knockback commit leaves the damage alone");
    // the rollback of a hitbox commit: restore before the commit, resim without it
    s_scn = (Scn){ .jab = true };
    start(NULL, false);
    place_for_jab();
    s_commit_at = 1, s_ckey = dmg_key, s_cowner = MARIO, s_cval = 60.0F;
    sim_save(&s_sim, snap0);
    play(0, 60);
    const u64 jc = sim_checksum(&s_sim);
    sim_load(&s_sim, snap0);
    s_commit_at = -1;
    play(0, 60);
    check(sim_checksum(&s_sim) == j0 && jc != j0, "a hitbox commit rolled back: the baseline's bytes");

    // 8. a throw and a weapon
    u32 th_motion = 0;
    u32 th_off = 0;
    for (u32 m = 0, nm = ssb64_move_count(&s_sim.world, mario); m < nm && !th_off; m++) {
        u32 n = ssb64_move_boxes(&s_sim.world, mario, m, boxes, 16);
        for (u32 b = 0; b < n; b++)
            if (boxes[b].op == 12 && boxes[b].has[SSB64_MV_TH_DAMAGE]) {
                th_off = boxes[b].off, th_motion = m;
                break;
            }
    }
    check(th_off != 0, "Mario's scripts list a throw (SetThrow) with its desc's file offset");
    start(NULL, false);
    mario = fighter(&s_sim, 0);
    const SSB64Char *mc = ssb64_char(&s_sim.world, mario);
    const u32 desc_v = mc->motion_base + th_off;
    const s32 td0 = FTThrowHitDesc_damage(ssb64_throw_desc(&s_sim.world, mario, desc_v));
    const s32 tkb0 = FTThrowHitDesc_knockback_base(ssb64_throw_desc(&s_sim.world, mario, desc_v));
    check(ssb64_throw_desc(&s_sim.world, mario, desc_v) == data_ptr(world_data(&s_sim.world, SM_GAME_SSB64), desc_v), "no commit: the desc itself");
    sm_param_commit(&s_sim.world.params, SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_FILE(th_off, SSB64_MV_TH_DAMAGE)), MARIO, (f32)(td0 + 7));
    const u8 *d = ssb64_throw_desc(&s_sim.world, mario, desc_v);
    check(FTThrowHitDesc_damage(d) == td0 + 7 && FTThrowHitDesc_knockback_base(d) == tkb0, "a throw damage commit: that field, nothing else");
    check(FTThrowHitDesc_damage(data_ptr(world_data(&s_sim.world, SM_GAME_SSB64), desc_v)) == td0, "the data is untouched");
    check(FTThrowHitDesc_damage(ssb64_throw_desc(&s_sim.world, mario, desc_v + FTThrowHitDesc_SIZE)) !=
              FTThrowHitDesc_damage(d) || td0 + 7 == 0, "the release desc after it is another key");
    (void)th_motion;
    sm_param_commit_clear(&s_sim.world.params, SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_FILE(th_off, SSB64_MV_TH_DAMAGE)), MARIO);

    {
        Entity *fb = ssb64_weapon_make(&s_sim.world, mario, SSB64_WP_FIREBALL, v3(0.0F, 100.0F, 0.0F));
        check(fb != NULL, "Mario makes a fireball");
        const s32 fd0 = fb ? ssb64_cweapon(fb)->damage : 0;
        const u32 kb0 = fb ? ssb64_cweapon(fb)->kbs : 0;
        const f32 sz0 = fb ? ssb64_cweapon(fb)->size : 0;
        s32 data_dmg = 0;
        check(ssb64_wp_shipped(&s_sim.world, mario, SSB64_WP_FIREBALL, SSB64_MV_DAMAGE, &data_dmg) && data_dmg == fd0, "the browser's shipped damage is what the weapon was made with");
        sm_param_commit(&s_sim.world.params, SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_WEAPON(SSB64_WP_FIREBALL, SSB64_MV_DAMAGE)), MARIO, 31.0F);
        sm_param_commit(&s_sim.world.params, SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_WEAPON(SSB64_WP_FIREBALL, SSB64_MV_SIZE)), MARIO, 100.0F);
        Entity *fb2 = ssb64_weapon_make(&s_sim.world, mario, SSB64_WP_FIREBALL, v3(0.0F, 100.0F, 0.0F));
        check(fb2 && ssb64_cweapon(fb2)->damage == 31 && ssb64_cweapon(fb2)->size == 50.0F, "a fireball made after the commit has its damage and size");
        check(fb2 && ssb64_cweapon(fb2)->kbs == kb0, "...and its other values are the data's");
        check(fb && ssb64_cweapon(fb)->damage == fd0 && ssb64_cweapon(fb)->size == sz0, "the one in flight keeps what it had");
    }

    // 9. the recorder
    printf("the recorder\n");
    const u64 r0 = run_walk(-1, 0, 0, 0, NULL, true);
    check(r0 == c0, "the recorder on: the same bytes as off");
    static SmParamRec recs[512];
    u32 n = sm_param_recent(recs, 512);
    bool saw_walk = false, saw_gravity = false;
    for (u32 i = 0; i < n; i++) {
        if (sm_param_game(recs[i].id) != SM_PARAM_GAME_SSB64 || sm_param_table(recs[i].id) != SM_PK_SSB64_ATTR) continue;
        char nm[96];
        const SmParamKeySpace *ks = sm_param_keyspace(SM_PK_SSB64_ATTR);
        if (!ks->name(sm_param_index(recs[i].id), nm, sizeof nm)) continue;
        if (!strcmp(nm, "ssb64.attr.walk_speed_mul") && sm_param_owner(recs[i].id) == MARIO && fabsf(recs[i].last - ship) < 1e-5F) saw_walk = true;
        if (!strcmp(nm, "ssb64.attr.gravity")) saw_gravity = true;
    }
    check(saw_walk, "the list has Mario's walk_speed_mul at its shipped value");
    (void)saw_gravity;
    start(NULL, true);
    place_for_jab();
    s_scn = (Scn){ .jab = true };
    s_commit_at = -1;
    play(0, 60);
    n = sm_param_recent(recs, 512);
    bool saw_hit = false;
    for (u32 i = 0; i < n; i++)
        if (sm_param_table(recs[i].id) == SM_PK_SSB64_MOVE && sm_param_game(recs[i].id) == SM_PARAM_GAME_SSB64 && sm_param_has_label(recs[i].id) &&
            sm_param_index(recs[i].id) == SSB64_MOVE_FILE(hb_off, SSB64_MV_DAMAGE))
            saw_hit = true;
    check(saw_hit, "the jab's damage argument is listed, labelled with its state");
    sm_param_enable(false);
    sm_param_clear();
}

int main(int argc, char **argv)
{
    no_data();
    const char *rom = argc > 1 ? argv[1] : SM_IMAGE_SSB64();
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP (with game data): %s\n", err);
        return s_fail ? 1 : 0;
    }
    s_assets = malloc(sizeof *s_assets);
    match_assets_init(s_assets);
    ssb64_match_begin(s_assets);
    s32 c0 = ssb64_match_add_char(s_assets, MARIO), c1 = ssb64_match_add_char(s_assets, FOX);
    if (c0 < 0 || c1 < 0 || ssb64_match_set_stage(s_assets, SSB64_GR_PUPUPU, err, sizeof err)) {
        printf("FAIL: match setup (%s)\n", err);
        return 1;
    }
    ssb64_match_end(s_assets);
    with_rom();
    match_assets_free(s_assets);
    free(s_assets);
    ssb64_rom_close();
    if (s_fail) printf("%d failures\n", s_fail);
    else printf("ok\n");
    return s_fail ? 1 : 0;
}
