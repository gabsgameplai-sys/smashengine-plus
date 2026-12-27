// enemy_test — the Subspace Emissary Primid (brawl_enemy.h): its import from the user's files and its hit rule (hit points, flinch, launch, the kill blow).
// The scripted machine (statuses, AI, motions, sounds, effects) needs a World and is checked by frontend_enemy. SKIPs (exit 0) without BRAWL_ISO. Checks: the
// subaction table and motion frame counts read from adventure_common.arc; the Punch's and Kick's hitboxes as the plain Primid's script branch has them; the hit rule.
//   build/brawl_enemy_test
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_disc.h"
#include "brawl_enemy.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

static BrawlEnemyData s_d;
#define NEAR(a, b) ((a) > (b) - 0.002F && (a) < (b) + 0.002F)

int main(void)
{
    const char *iso = getenv("BRAWL_ISO");
    if (!iso || !iso[0]) {
        printf("SKIP: BRAWL_ISO not set\n");
        return 0;
    }
    char err[256];
    BrawlDisc *disc = brawl_disc_open(iso, err, sizeof err);
    if (!disc) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    BrawlFs fs = { disc };
    CHECK(brawl_enemy_load(&fs, 23, &s_d));
    CHECK(s_d.nsub == 93 && s_d.kind == 23);
    s32 wait = brawl_enemy_sub(&s_d, "Wait1"), punch = brawl_enemy_sub(&s_d, "Punch"), walk = brawl_enemy_sub(&s_d, "Walk"), kick = brawl_enemy_sub(&s_d, "Kick");
    CHECK(wait == 0 && punch >= 0 && walk >= 0 && kick >= 0);
    CHECK(s_d.sub[wait].nframes == 101 && s_d.sub[punch].nframes == 31 && s_d.sub[walk].nframes == 51);
    // the blows sit in "if kind == 31" (the Big Primid's three 8% hitboxes): the plain Primid's are the else's, two of 4% (Punch) and two of 5% (Kick); claim brawl.enemy.hitbox-branch
    CHECK(s_d.sub[punch].nhb == 2 && s_d.sub[punch].hb[0].damage == 4.0F && s_d.sub[punch].hb[1].damage == 4.0F);
    CHECK(s_d.sub[kick].nhb == 2 && s_d.sub[kick].hb[0].damage == 5.0F);
    // the windows: up at frame 10, both gone at 16 (06 04); the hand posed ahead of the body; the hit sound bits (a punch, a kick: claim brawl.enemy.hit-sound)
    CHECK(s_d.sub[punch].hb[0].frame == 10 && s_d.sub[punch].hb[0].end == 16 && s_d.sub[punch].hb[1].end == 16);
    CHECK(s_d.sub[punch].hb[0].ntrack == 6 && s_d.sub[punch].hb[0].trk[0][2] > 8.0F && s_d.sub[punch].hb[0].trk[0][2] < 20.0F);
    CHECK(((s_d.sub[punch].hb[0].flags >> 9) & 31) == 1 && ((s_d.sub[punch].hb[0].flags >> 6) & 3) == 0 && ((s_d.sub[kick].hb[0].flags >> 6) & 3) == 1);
    // (Walk's TransN: 0.3999 a frame, at the model's scale 1.4 as the root's scale carries it: the game's RunLoop 1.627 against 1.633; claim brawl.tabuu.giant-move)
    CHECK(s_d.sub[walk].move_z > 0.55F && s_d.sub[walk].move_z < 0.57F);
    // a Big Primid's archive answers the same If with the true branch
    {
        static BrawlEnemyData big;
        if (brawl_enemy_load(&fs, 31, &big)) {
            s32 bp = brawl_enemy_sub(&big, "Punch");
            CHECK(big.kind == 31 && bp >= 0 && big.sub[bp].nhb == 3 && big.sub[bp].hb[0].damage == 8.0F);
        }
    }

    // --- hit points (claims brawl.enemy.hp, brawl.enemy.death): HP = word0 + word1 * D, D the difficulty table's entry (m41:3e50, m41:3678)
    CHECK(s_d.param[BEN_P_HP] == 10.0F && s_d.param[BEN_P_HP_SCALE] > 1.399F && s_d.param[BEN_P_HP_SCALE] < 1.401F);
    CHECK(s_d.param[BEN_P_FLINCH] == 13.0F && s_d.param[BEN_P_FLINCH_SCALE] > 0.899F && s_d.param[BEN_P_FLINCH_SCALE] < 0.901F);
    // the table agrees with the SSBWiki's listed Primid HP (secondary source: https://www.ssbwiki.com/Primid): lowest difficulty 10.7 .. 12.38, highest 22.6 .. 24
    CHECK(NEAR(brawl_enemy_hp_at(&s_d, 1, 2), 10.7F) && NEAR(brawl_enemy_hp_at(&s_d, 1, 3), 12.38F));
    CHECK(NEAR(brawl_enemy_hp_at(&s_d, 5, 11), 22.6F) && NEAR(brawl_enemy_hp_at(&s_d, 5, 12), 24.0F));
    CHECK(NEAR(brawl_enemy_common(&s_d, 3066), 1.5F) && NEAR(brawl_enemy_common(&s_d, 3027), 0.03F));
    // the AI's distance zones (words 14..16) and slot weights (words 2..6)
    CHECK(s_d.param[14] == 25.0F && s_d.param[15] == 90.0F && s_d.param[16] == 450.0F && s_d.param[17] == 90.0F);
    CHECK(s_d.param[2] == 25.0F && s_d.param[3] == 10.0F && s_d.param[4] == 20.0F && s_d.param[5] == 8.0F && s_d.param[6] == 15.0F);
    {
        BrawlEnemy e;
        brawl_enemy_spawn(&e, &s_d, 0.0F, 0.0F, true, 1u);
        brawl_enemy_set_level(&e, &s_d, 2, 5);
        f32 hp0 = e.hp;
        CHECK(NEAR(hp0, 14.62F) && e.spent == 0 && NEAR(e.la_f[12], 3.3F));
        // a weak hit (knockback within the flinch limit 13 + 0.9 D) flinches in place, takes the hit points off, and does not launch
        BrawlEnemyHit weak = { 2.0F, 50.0F, 0.0F, 0.0F, 361, 0, 1.0F, 0 };
        CHECK(brawl_enemy_take_hit(&e, &s_d, &weak));
        CHECK(NEAR(e.hp, hp0 - 2.0F) && e.spent == 0 && e.react == 0 && e.hit_new && e.vx == 0.0F && e.vy == 0.0F);
        // a strong hit launches it without ending it
        BrawlEnemyHit strong = { 3.0F, 100.0F, 30.0F, 0.0F, 361, 0, 1.0F, 0 };
        CHECK(brawl_enemy_take_hit(&e, &s_d, &strong));
        CHECK(NEAR(e.hp, hp0 - 5.0F) && e.spent == 0 && e.react == 1 && e.vx != 0.0F);
        // m41:108f8: at least the floor VAL[3067] x VAL[3050] = 105 knockback units: 15 reaction frames (x 0.5 x 0.2857), a speed of 1.575 (x 0.03 x 0.5)
        CHECK(e.hitstun >= 15 && (e.vx * e.vx + e.vy * e.vy) >= 1.575F * 1.575F - 0.01F);
        // the hit that takes the last hit points marks it spent (LA-Bit 0) and launches it hard even though it was a weak one (the kill blow: speed held to 2..5)
        BrawlEnemyHit last = { 20.0F, 50.0F, 0.0F, 0.0F, 361, 0, 1.0F, 0 };
        CHECK(brawl_enemy_take_hit(&e, &s_d, &last));
        f32 sp = e.vx < 0.0F ? -e.vx : e.vx;
        CHECK(e.spent == 1 && (e.la_b & 1u) && e.react == 2 && e.hp == 0.0F && e.alive == 1 && sp > 1.0F && e.vy > 0.0F);
        CHECK((e.vx * e.vx + e.vy * e.vy) >= 1.95F && (e.vx * e.vx + e.vy * e.vy) <= 12.26F);   // (a speed of 2..5, then x VAL[3052] 0.7)
        CHECK(e.hitstun == 120);   // (the kill blow's reaction: the enemy's own VAL[3051])
        // without the hit points' rule the same blows only launch: hp -1 (word0 = -1) is "none"
        BrawlEnemyData *nd = malloc(sizeof *nd);
        *nd = s_d;
        nd->param[BEN_P_HP] = -1.0F;
        brawl_enemy_spawn(&e, nd, 0.0F, 0.0F, true, 1u);
        for (int k = 0; k < 10; k++) brawl_enemy_take_hit(&e, nd, &last);
        CHECK(e.hp == -1.0F && e.spent == 0 && e.alive == 1);
        free(nd);
    }
    // the enemy's own value block (header word 6): 3050 the knockback scale, 3051 / 3052 the kill blow's frames and speed scale; the Big Primid's knockback scale 0.35
    CHECK(NEAR(brawl_enemy_common(&s_d, 3050), 1.0F) && NEAR(brawl_enemy_common(&s_d, 3051), 120.0F) && NEAR(brawl_enemy_common(&s_d, 3052), 0.7F));
    // the statuses' situations (data root word 9): the Fall (0) an air status, the Landing (1) a ground one; the damage motion's cut points (m41:fd44: 10 / 21 / 32)
    CHECK(s_d.st_sit[0] != 0 && s_d.st_sit[1] == 0);
    CHECK(brawl_enemy_damage_level(&s_d, 9.9F) == 0 && brawl_enemy_damage_level(&s_d, 10.0F) == 1 && brawl_enemy_damage_level(&s_d, 21.0F) == 2 && brawl_enemy_damage_level(&s_d, 40.0F) == 3);
    {
        BrawlEnemyData *bd = malloc(sizeof *bd);
        CHECK(brawl_enemy_load(&fs, 31, bd) && bd->kind == 31);
        CHECK(NEAR(brawl_enemy_common(bd, 3050), 0.35F) && NEAR(brawl_enemy_hp_at(bd, 2, 5), 28.0F + 3.6F * 3.3F));
        free(bd);
    }
    // the weapons' descriptors (IC 44028..44031; claim brawl.enemy.weapon-descriptor) and where each throw asks for them (claim brawl.enemy.weapon-spawn)
    {
        BrawlEnemyData *wd = malloc(sizeof *wd);
        CHECK(brawl_enemy_load(&fs, 32, wd) && wd->kind == 32);
        const BrawlEnemyWpn *bm = &wd->wpn[1], *bh = &wd->wpn[2];   // the boomerang (N / air) and its Hi throw
        CHECK(bm->valid && bm->life == 110 && bm->model == 1 && bm->bone == 19 && bm->slot == 1 && NEAR(bm->scale, 1.4F) && NEAR(bm->acc, -0.075F));
        CHECK(NEAR(bm->spd[0], 3.3F) && NEAR(bm->spd[2], 3.3F) && NEAR(bm->ang[0], 0.0F) && bh->valid && NEAR(bh->ang[0], 90.0F) && NEAR(bh->spd[0], 2.8F) && NEAR(bh->acc, -0.06F));
        CHECK(bm->nhb == 1 && bm->hb[0].damage == 8.0F && bm->hb[0].angle == 60 && bm->hb[0].kbg == 35.0F && bm->hb[0].bkb == 85.0F && NEAR(bm->hb[0].radius, 2.5F));
        CHECK(NEAR(bm->hb[0].per_d[0], 2.2F) && NEAR(bm->hb[0].per_d[1], 0.6F));   // (06 19's per-D rates: claim brawl.enemy.hitbox-event)
        s32 tn = brawl_enemy_sub(wd, "BoomerangThrowN"), th = brawl_enemy_sub(wd, "BoomerangThrowHi");
        CHECK(tn >= 0 && wd->sub[tn].nw == 1 && wd->sub[tn].wdesc[0] == 1 && wd->sub[tn].wfr[0] == 49 && wd->sub[tn].wpos[0][2] > 5.0F);   // (forward of the body: the hand)
        CHECK(th >= 0 && wd->sub[th].nw == 1 && wd->sub[th].wdesc[0] == 2 && wd->sub[th].wfr[0] == 29 && wd->sub[th].wpos[0][1] > 10.0F);    // (the Hi throw: over the head)
        BrawlEnemyData *fd = malloc(sizeof *fd), *sd = malloc(sizeof *sd);
        CHECK(brawl_enemy_load(&fs, 33, fd) && fd->wpn[1].valid && fd->wpn[1].life == 50 && fd->wpn[1].model == -1 && fd->wpn[1].bone == 6 && fd->wpn[1].hb[0].damage == 4.0F);
        CHECK(brawl_enemy_load(&fs, 34, sd) && sd->wpn[1].life == 90 && sd->wpn[3].life == 120 && sd->wpn[3].hb[0].damage == 14.0F && sd->wpn[1].flags[1] == 1 && wd->wpn[1].flags[1] == 0);
        free(sd), free(fd), free(wd);
    }
    // the level files' kinds (claims brawl.enemy.level-archives, brawl.enemy.accessors): kind k is the pair 2k / 2k + 1 of a level file's child 1.0 when adventure_common.arc has
    // none (kind 0, the Goomba, is a child index adventure_common.arc uses for something else); each class's own accessor offsets give its IC floats / ints and tables
    {
        BrawlEnemyData *gd = malloc(sizeof *gd), *md = malloc(sizeof *md);
        BrawlEnemyHome home;
        CHECK(brawl_enemy_home_open(&fs, 16, &home) && home.home == &home.inner && !strcmp(home.where, "400008.pac"));
        brawl_enemy_home_close(&home);
        CHECK(brawl_enemy_home_open(&fs, 23, &home) && home.home == &home.common);
        brawl_enemy_home_close(&home);
        CHECK(brawl_enemy_load(&fs, 0, gd) && gd->kind == 0 && gd->nsub == 16 && brawl_enemy_sub(gd, "WalkL") == 12 && NEAR(gd->icf[0], 0.6F) && gd->ici[0] == 210);
        CHECK(NEAR(gd->param[BEN_P_HP], 4.0F) && gd->sub[12].move_z != 0.0F);   // (the Goomba's stride is along x: the longer travel of TransN)
        CHECK(brawl_enemy_load(&fs, 16, md) && md->kind == 16 && md->nsub == 20 && NEAR(md->icf[0], 76.0F) && NEAR(md->icf[1], 21.0F) && NEAR(md->icf[2], 20.0F) && md->ici[0] == 2);
        CHECK(md->nkin == 28 && NEAR(md->kin[37 - 14][1], 2.2F) && NEAR(md->kin[38 - 14][3], -0.16F));   // (the JumpKick's records 37 / 38: the push and its gravity)
        CHECK(brawl_enemy_acc(16) && brawl_enemy_acc(16)->np == 15 && brawl_enemy_acc(23) && brawl_enemy_acc(23)->np == 34 && brawl_enemy_acc(32) == brawl_enemy_acc(23));
        free(gd), free(md);
    }
    // the Paratroopa and the Pacci (claims brawl.enemy.search-units, brawl.enemy.path-energy, brawl.enemy.kinetic-ops): their subactions, the three search units each (the id words
    // and the search intervals), the kinetic records of type 21 (the path energies 66 02 names), the bob's pair (23 / 24) and the param zones
    {
        BrawlEnemyData *pd = malloc(sizeof *pd), *cd = malloc(sizeof *cd);
        CHECK(brawl_enemy_load(&fs, 25, pd) && pd->kind == 25 && pd->nsub == 18 && brawl_enemy_sub(pd, "Bite") == 0 && brawl_enemy_sub(pd, "Fly") == 4);
        CHECK(pd->nsu == 3 && pd->su_int[0] == 18 && pd->su_int[1] == 25 && pd->su_int[2] == 18 && NEAR(pd->param[14], 25.0F) && NEAR(pd->param[16], 80.0F) && NEAR(pd->icf[2], 100.0F));
        CHECK(pd->nkin == 22 && pd->kin[0][0] == 21.0F && pd->kin[1][0] == 21.0F && NEAR(pd->kin[9][1], -1.0F) && NEAR(pd->kin[9][3], 0.0435851F) && NEAR(pd->kin[10][3], -0.0435851F) && NEAR(pd->kin[10][5], -1.0F));
        CHECK(pd->sub[0].nhb == 2 && pd->sub[0].hb[0].damage == 4.0F && NEAR(pd->sub[0].hb[0].radius, 5.2F) && NEAR(pd->sub[0].hb[0].per_d[0], 2.2F));   // (the Bite: two hitboxes of 4 + 2.2 D)
        CHECK(brawl_enemy_load(&fs, 2, cd) && cd->nsub == 14 && brawl_enemy_sub(cd, "Attack") == 7 && cd->nsu == 3 && cd->su_int[0] == 30 && cd->su_int[1] == 14 && cd->su_int[2] == 24);
        // (its Attack puts up 8: BEN_MAX_HB 10 since R9-TABUU-B keeps them all, 6 before)
        CHECK(cd->sub[7].nhb == 8 && cd->sub[7].hb[0].damage == 1.0F && NEAR(cd->icf[0], 240.0F) && NEAR(cd->icf[2], 340.0F) && cd->sub[1].nhb == 1 && cd->sub[1].hb[0].damage == 12.0F);
        // the units' areas (claim brawl.enemy.area-records): the unit ids name areas 6.. and their records are the area module's; the Paratroopa's bite / swoop / jump boxes,
        // the stomp circle (group 13), the Pacci's notice / chase / attack boxes, the Goomba's second one growing with the level's D, the Primid's screen-sized ones
        CHECK(pd->narea == 5 && pd->su_id[0] == 6 && pd->su_id[1] == 7 && pd->su_id[2] == 8);
        CHECK(pd->area[0].group == 11 && pd->area[0].shape == 0 && NEAR(pd->area[0].x, 8.0F) && NEAR(pd->area[0].y, 9.0F) && NEAR(pd->area[0].w, 17.0F) && NEAR(pd->area[0].h, 22.0F));
        CHECK(NEAR(pd->area[1].x, 30.0F) && NEAR(pd->area[1].w, 175.0F) && NEAR(pd->area[1].h, 80.0F) && NEAR(pd->area[2].w, 30.0F) && NEAR(pd->area[2].h, 15.0F));
        CHECK(pd->area[3].group == 13 && pd->area[3].shape == 1 && NEAR(pd->area[3].y, 8.0F) && NEAR(pd->area[3].w, 2.0F) && pd->area[4].group == 14);
        CHECK(cd->narea == 4 && NEAR(cd->area[0].w, 240.0F) && NEAR(cd->area[0].h, 200.0F) && NEAR(cd->area[0].x, 15.0F) && NEAR(cd->area[1].w, 250.0F) && NEAR(cd->area[2].w, 44.0F) && NEAR(cd->area[2].h, 19.0F));
        BrawlEnemyData *gd = malloc(sizeof *gd), *prd = malloc(sizeof *prd);
        CHECK(brawl_enemy_load(&fs, 0, gd) && gd->nsu == 2 && gd->narea == 3 && NEAR(gd->area[1].w, 120.0F) && NEAR(gd->area[1].wk, 8.0F) && NEAR(gd->area[1].h, 195.0F));
        CHECK(brawl_enemy_load(&fs, 23, prd) && prd->nsu == 12 && prd->narea == 11 && prd->su_id[7] == 13 && NEAR(prd->area[7].w, 1280.0F) && NEAR(prd->area[7].h, 960.0F) && NEAR(prd->area[6].x, 60.0F));
        // the motion paths (claim brawl.enemy.path-model): the Jyakeel's is its level's (200 frames, looped), the Killer's a path played once (241 frames from (-150, 250) to (270, 166)),
        // the Paratroopa's own level places none: it takes the Jungle's (060001), a closed loop of 140..480 frames
        BrawlEnemyData *jd = malloc(sizeof *jd), *kd = malloc(sizeof *kd);
        CHECK(brawl_enemy_load(&fs, 3, jd) && jd->nsub == 1 && jd->npath == 200 && jd->path_loop && jd->path_level && NEAR(jd->param[BEN_P_HP], -1.0F));
        CHECK(brawl_enemy_load(&fs, 13, kd) && kd->npath == 241 && !kd->path_loop && kd->path_level && kd->path[0][0] > -150.1F && kd->path[0][0] < -149.9F && kd->path[0][1] > 249.9F && kd->path[0][1] < 250.1F && kd->path[240][0] > 269.8F && kd->path[240][0] < 270.0F && kd->path[240][1] > 165.9F && kd->path[240][1] < 166.1F);
        CHECK(pd->npath >= 140 && pd->npath <= 480 && pd->path_loop && pd->path_level);
        free(gd), free(prd), free(jd), free(kd);
        free(pd), free(cd);
    }
    // PB-B-SSE10 part RUN (research/brawl/subspace.md §19): the Killer's kinetic records (the type 22 path, the heading speed along +z 35785, the turning type 2 at 1.2 a frame, the roll
    // type 7) and its byte constant IC 24000 (lbz: 0 in its archive, 1 in the EPSP of the homing placements: claim brawl.enemy.epsp); a class's weapon tables (the Spaak's 65 0E
    // name IC 44007..44009); the range tables 65 06..09 read; the model's turn (a world z turn of 90 degrees points +z up; 05 04 keeps it in the world across the facing's change)
    {
        BrawlEnemyData *kd = malloc(sizeof *kd), *hd = malloc(sizeof *hd), *sd = malloc(sizeof *sd), *bd = malloc(sizeof *bd);
        CHECK(brawl_enemy_load(&fs, 13, kd) && kd->kind == 13 && kd->nkin == 9 && kd->kin[0][0] == 22.0F && NEAR(kd->kin[1][1], 1.1F) && NEAR(kd->kin[1][9], 35785.0F));
        CHECK(kd->kin[2][0] == 2.0F && NEAR(kd->kin[2][1], 1.2F) && kd->kin[5][0] == 7.0F && kd->ici[0] == 0 && kd->ici[1] == 20 && kd->narea == 3 && kd->area[2].group == 13);
        CHECK(brawl_enemy_load(&fs, BEN_PLACED + 13, hd) && hd->kind == 13 && hd->ici[0] == 1 && hd->ici[1] == 20 && brawl_enemy_base_kind(BEN_PLACED + 13) == 13);
        CHECK(brawl_enemy_load(&fs, 15, sd) && sd->wpn_tab[0] == 9 && sd->wpn_tab[1] == 7 && sd->wpn_tab[2] == 8 && sd->wpn[0].valid && sd->wpn[0].life == 90 && sd->wpn[1].life == 120);
        CHECK(brawl_enemy_load(&fs, 20, bd) && brawl_enemy_sub(bd, "CopyBirth") == 3 && brawl_enemy_sub(bd, "CopyBorn") == 4);
        CHECK(s_d.wpn_tab[0] == 28 && s_d.wpn_tab[3] == 31);
        BrawlEnemy e;
        brawl_enemy_spawn(&e, kd, 0.0F, 0.0F, true, 1);
        f32 ax[3];
        brawl_enemy_axis(&e, 35785, ax);
        CHECK(NEAR(ax[0], 1.0F) && NEAR(ax[1], 0.0F) && !e.rot_on);
        brawl_enemy_rotate(&e, 2, 90.0F, true);   // (the world's z, counter-clockwise: +z from +x to +y)
        brawl_enemy_axis(&e, 35785, ax);
        CHECK(e.rot_on && ax[0] > -0.001F && ax[0] < 0.001F && NEAR(ax[1], 1.0F));
        e.facing_right = 0;   // (05 00 then 05 04: the facing turns, the model keeps its world orientation)
        brawl_enemy_rot_keep(&e);
        brawl_enemy_axis(&e, 35785, ax);
        CHECK(ax[0] > -0.001F && ax[0] < 0.001F && NEAR(ax[1], 1.0F));
        free(kd), free(hd), free(sd), free(bd);
    }
    printf("PASS: Primid %u subactions, Punch %d frames, %u hitboxes of %g%%\n", s_d.nsub, s_d.sub[punch].nframes, s_d.sub[punch].nhb, (double)s_d.sub[punch].hb[0].damage);
    return 0;
}
