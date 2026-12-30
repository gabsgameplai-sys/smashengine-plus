// sm4sh_art_inhale.c — the articles the captures make around the fighter they hold (R4-S4-ROSAKIRBY): Kirby's and Dedede's spat star
// (starmissile: Kirby's kind 11, Dedede's kind 40) and the egg of Yoshi's Egg Lay (tamago, kind 54). Neither runs its MSC: where they stand is
// the game's code, fitted to the Cemu recordings named at each rule (claims sm4sh.inhale.star-article, sm4sh.yoshi.egg-lay-article). The fighter
// they carry is moved by sm4sh_inhale.c (the star's path, the egg's flight); these follow it, and the star carries its game script's box.
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "sm4sh_weapon.h"

#define DEG 0.0174532925F

// The star (kirby sp_n_spit_a 477 .. 501, sp_n_spit / sp_n_copy 477 .. 486, dedede sp_n_spit 485 .. 514): made as the fighter is let go as the
// star (0xE5), it stands on that fighter's place every tick (the probe's item and fighter places are equal to the last digit), its frame counting
// from 0; it goes the tick the fighter leaves the star. Its box is its motion 0's game script (Kirby's: Special_Hitbox(0, .. 45, 78, 0, 70, 2.5 ..)
// on its top joint; Dedede's: 70, 70, 0, 70, 2 on joint 2000), with no damage of its own: the probe reads the fighter it carries's fighter_param
// field 189, "Damage from Inhale" (Fox 12: kirby sp_n_copy, sp_n_spit_a, dedede sp_n_spit; Mario 15: kirby sp_n_copy_mario_b), the field of
// the 1.1.7 files (354 fields); with other files the inhale block's 12 of fighter_param_common (437 Kirby's, 460 Dedede's). The probe's life field reads
// the star's vl number, which no recording shows counting: Kirby's group 19 column 19 (50), Dedede's group 19 column 2 (30). Its speed field
// reads the flight's step (the star's speed along its direction: sm4sh_inhale.c star_move).
static const struct {
    const char *fighter;
    u16 dmg_cp;   // fighter_param_common: its box's damage
    u8 life_col;  // vl group 19: the probe's life field
} kStar[] = { { "kirby", 437, 19 }, { "dedede", 460, 2 } };
#define STAR_DMG_FP 189u

// The egg (yoshi sp_n_egg 433 .. 518; one recording, Fox at 7.35 %): made the tick the fighter is laid (0xED), its owner that fighter (the probe
// reads its port), state 2 and motion 8, gone the tick the fighter breaks out. It has no box. Its place is the fighter's plus a point 5.17 over
// the fighter's place turned by the egg's rock (every point of the loop is 5.17 from the fighter's place: the egg leans about its foot), a 13-frame
// loop on the fighter's frame (the fighter's x offset by facing), scaled while it is laid: 0.45 + 0.0275 a frame from its first (0.4775 on it, full
// size on its 20th, 452; the same scale fits x and y to the third digit).
#define EGG_SCALE0 0.45F
#define EGG_SCALE_STEP 0.0275F
#define EGG_STATE 2
#define EGG_MOTION 8
static const f32 kEggRock[13][2] = {   // (x, y) at full size by the fighter's frame (448 .. 471, after the scale's ramp: one loop repeats exactly)
    { 1.345F, 4.993F }, { 0.830F, 5.104F }, { 0.272F, 5.164F }, { -0.299F, 5.162F }, { -0.803F, 5.108F }, { -1.169F, 5.037F }, { -1.332F, 4.996F },
    { -1.260F, 5.015F }, { -0.998F, 5.073F }, { -0.596F, 5.136F }, { -0.104F, 5.170F }, { 0.420F, 5.154F }, { 0.918F, 5.089F },
};

bool sm4sh_arti_is(const Sm4shWeaponDef *d) { return d && (d->art == S4ART_SPITSTAR || d->art == S4ART_LAYEGG || d->art == S4ART_HAT); }

static s32 def_of(const World *w, const Entity *owner, u8 art)
{
    const Sm4shChar *ch = sm4sh_char(w, owner);
    for (u32 i = 0; ch && i < ch->nweapons; i++)
        if (ch->weapons[i].art == art) return (s32)i;
    return -1;
}

// An article of `maker`'s weapons, credited to `owner` (the egg's is the fighter in it), riding the fighter `rider`.
static Entity *spawn(World *w, Entity *maker, Entity *owner, Entity *rider, s32 def)
{
    const Sm4shWeaponDef *d = &sm4sh_char(w, maker)->weapons[def];
    u32 *serial = sm4sh_weapon_serial(w);
    Entity *e = article_spawn(w, &kSm4shGame, owner, d->kind, (*serial)++, SM_ARTF_PROJECTILE | SM_ARTF_PIERCE);
    if (!e) return NULL;
    memset(e->game_ext, 0, sizeof e->game_ext);
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->magic = S4_WEAPON_MAGIC;
    x->def = (u8)def;
    x->chr = maker->fighter.chr;
    x->lr = (s8)(rider->posture.facing < 0 ? -1 : 1);
    x->situation = 2;
    x->prev_status = x->next_status = -1;
    x->rate = 1.0F;
    x->atk_mul = 1.0F;
    x->move = sm4sh_cext(maker)->motion;
    x->instance = sm4sh_cext(maker)->attack_instance;
    x->gen_status = sm4sh_cext(maker)->status;
    x->stuck_vic = -1;
    x->rider = (s8)entity_index(w, rider);
    e->posture.facing = x->lr;
    e->situation = SM_AIR;
    e->posture.pos = e->posture.pos_prev = rider->posture.pos;
    for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
    x->created = 1;
    return e;
}

static Entity *rider_of(World *w, const Entity *e)
{
    const s32 r = sm4sh_cwext(e)->rider;
    if (r < 0 || r >= w->nentities) return NULL;
    Entity *v = &w->entities[r];
    return v->kind == SM_KIND_FIGHTER && v->game == SM_GAME_SM4SH ? v : NULL;
}

void sm4sh_arti_star_make(World *w, Entity *g, Entity *v, f32 speed)
{
    const s32 def = def_of(w, g, S4ART_SPITSTAR);
    if (def < 0) return;
    const Sm4shChar *c = sm4sh_char(w, g);
    u32 k = 0;
    while (k < SM_ARRAY_COUNT(kStar) && strcmp(kStar[k].fighter, c->base.name)) k++;
    if (k == SM_ARRAY_COUNT(kStar)) return;
    Entity *e = spawn(w, g, g, v, def);
    if (!e) return;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->lr = (s8)(g->posture.facing < 0 ? -1 : 1);   // (the grabber's way, as the star's path)
    e->posture.facing = x->lr;
    x->iint[4] = x->iint[3] = (s32)sm4sh_vl(w, g, c, 19, kStar[k].life_col);
    x->ifloat[0] = sm4sh_char(w, v)->nfp == 354 ? sm4sh_fp_plain(w, v, STAR_DMG_FP) : sm4sh_cp(w, g, kStar[k].dmg_cp);
    sm4sh_weapon_motion_start(w, e, 0);
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].damage = x->ifloat[0];
    const Sm4shExt *xv = sm4sh_cext(v);
    x->speed[0] = xv->sf[0] * speed, x->speed[1] = xv->sf[1] * speed;
}

void sm4sh_arti_egg_make(World *w, Entity *g, Entity *v)
{
    const s32 def = def_of(w, g, S4ART_LAYEGG);
    if (def < 0) return;
    Entity *e = spawn(w, g, v, v, def);
    if (!e) return;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->lr = 1;   // (the probe reads 1)
    e->posture.facing = 1;
    x->status = EGG_STATE;
    x->motion = EGG_MOTION;
    x->sint[0] = v->posture.facing < 0 ? -1 : 1;   // the rock's x by the fighter's facing (recorded facing right only: Tier 4 for the left)
}

// The egg's place on its fighter (its frame in the egg's loop, the article's own frame for the scale); its rock's angle and scale for the drawing.
static void egg_place(Entity *e, const Entity *v)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shExt *xv = sm4sh_cext(v);
    s32 f = (s32)xv->frame;
    f = ((f % 13) + 13) % 13;
    f32 s = EGG_SCALE0 + EGG_SCALE_STEP * (x->frame + 1.0F);
    if (s > 1.0F) s = 1.0F;
    const f32 ox = kEggRock[f][0] * (f32)x->sint[0], oy = kEggRock[f][1];
    e->posture.pos = v3(v->posture.pos.x + s * ox, v->posture.pos.y + s * oy, 0.0F);
    x->ifloat[0] = sm4sh_atan2(ox, oy);   // (the rock, radians: the egg leans by it about its foot)
    x->ifloat[1] = s;
}

// Kirby's copy (kirby sp_n_copy, sp_n_copy_fox_b, _mario_b, _fox_appeal_lw / _hi): the Drink's star makes his hat (the hat article, kind 12, no
// motion and no box) on the same tick; it stands on his joint BodyBN as his pose stands at the tick's end (the probe's place equals the joint's to
// 0.0005 through 477 .. 486), its first record on the ground (situation 0), the rest in the air. It goes the tick the copy does (a taunt's first,
// 520); the copy's loss makes the star he lets go (the starmissile in its status 1 and motion 4: no box): 4 over his place, (0.67, 2.67) with his
// facing, falling 0.1 a tick (Kirby's vl group 19 columns 14, 15, 16), gone after 49 records (its life, column 19: 50; 520 .. 568 in both).
#define LOSE_DY 4.0F
enum { LOSE_STATUS = 1, LOSE_MOTION = 4, LOSE_VX = 14, LOSE_VY = 15, LOSE_GRAVITY = 16, LOSE_LIFE = 19 };

static void hat_place(World *w, Entity *e, const Entity *o)
{
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    Mat43 m[SM_MAX_BONES];
    const u32 nb = d && d->hold_joint >= 0 ? sm4sh_pose_world(w, o, m) : 0;
    e->posture.pos = d && d->hold_joint >= 0 && (u32)d->hold_joint < nb ? v3(m[d->hold_joint].m[3][0], m[d->hold_joint].m[3][1], m[d->hold_joint].m[3][2])
                                                                         : o->posture.pos;
}

void sm4sh_arti_hat_make(World *w, Entity *g)
{
    const s32 def = def_of(w, g, S4ART_HAT);
    if (def < 0) return;
    Entity *e = spawn(w, g, g, g, def);
    if (!e) return;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->situation = 0;   // (its first record)
    x->motion = -1;
    x->iint[1] = 1, x->iint[2] = 25;   // (the probe's work ints)
    x->rider = -1;
}

// The copy's look (S4P-KIRBY): fighter/kirby/model holds a hat per copy (one joint, TopN or CenterN, worn on his BodyBN as the hat article
// stands) and, for the copies that change his whole look, a body of his own skeleton per costume (fitkirby<fighter>/cNN with his body's 4732-byte
// model.vbn: Donkey Kong's hair and tie, Mr. Game & Watch's flat black, Falco's, Wii Fit Trainer's). Olimar's, Pac-Man's and Mega Man's
// fitkirby folders are hats (a one- or few-joint skeleton, TopN first) worn like the others. Matched by folder name; the Miis' hats
// (miiparts, miipartshead: the Mii's own hair) are not mapped.
static const struct { const char *fighter, *model; } kCopyModel[] = {
    { "mario", "mariocap" }, { "luigi", "luigicap" }, { "peach", "peachcap" }, { "koopa", "koopacap" }, { "yoshi", "yoshicap" },
    { "rosetta", "rosettacap" }, { "koopajr", "koopajrcap" }, { "wario", "wariohelmet" }, { "diddy", "diddycap" }, { "littlemac", "littlemaccap" },
    { "link", "linkcap" }, { "zelda", "zeldacap" }, { "sheik", "sheikcap" }, { "ganon", "ganoncap" }, { "toonlink", "toonlinkcap" },
    { "samus", "samushelmet" }, { "szerosuit", "szerosuithair" }, { "pit", "pitparts" }, { "palutena", "palutenacap" }, { "marth", "marthcap" },
    { "ike", "ikecap" }, { "reflet", "refletcap" }, { "duckhunt", "duckhuntparts" }, { "dedede", "dededecrown" }, { "metaknight", "metaknightmask" },
    { "fox", "foxear" }, { "pikachu", "pikachucap" }, { "lizardon", "pokelizardoncap" }, { "lucario", "lucariocap" }, { "purin", "purinparts" },
    { "gekkouga", "gekkougacap" }, { "robot", "robotgoggle" }, { "ness", "nesscap" }, { "captain", "captainhelmet" }, { "murabito", "murabitocap" },
    { "shulk", "shulkparts" }, { "mariod", "mariodparts" }, { "pitb", "pitbparts" }, { "lucina", "lucinamask" }, { "sonic", "soniccap" },
    { "mewtwo", "mewtwocap" }, { "lucas", "lucascap" }, { "roy", "roycap" }, { "ryu", "ryucap" }, { "cloud", "cloudcap" },
    { "bayonetta", "bayonettacap" }, { "kamui", "kamuicap" },
    { "donkey", "fitkirbydonkey" }, { "gamewatch", "fitkirbygamewatch" }, { "falco", "fitkirbyfalco" }, { "pikmin", "fitkirbypikmin" },
    { "wiifit", "fitkirbywiifit" }, { "pacman", "fitkirbypacman" }, { "rockman", "fitkirbyrockman" },
};

const char *sm4sh_kirby_copy_model(const World *w, const Entity *kirby, bool *whole)
{
    if (whole) *whole = false;
    if (!kirby || kirby->kind != SM_KIND_FIGHTER || !sm4sh_work_flag((World *)w, (Entity *)kirby, 0x2000009Au)) return NULL;
    const s32 k = sm4sh_work_int((World *)w, (Entity *)kirby, 0x100000A4u);
    const char *nm = k >= 0 && k < SM4SH_NKINDS_V117 ? kSm4shKindNamesV117[k] : NULL;
    for (u32 i = 0; nm && i < sizeof kCopyModel / sizeof kCopyModel[0]; i++)
        if (!strcmp(kCopyModel[i].fighter, nm)) {
            if (whole) *whole = !strcmp(nm, "donkey") || !strcmp(nm, "gamewatch") || !strcmp(nm, "falco") || !strcmp(nm, "wiifit");
            return kCopyModel[i].model;
        }
    return NULL;
}

void sm4sh_arti_copy_lose(World *w, Entity *g)
{
    const s32 def = def_of(w, g, S4ART_SPITSTAR);
    if (def < 0) return;
    const Sm4shChar *c = sm4sh_char(w, g);
    Entity *e = spawn(w, g, g, g, def);
    if (!e) return;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->rider = -1;
    x->status = LOSE_STATUS;
    sm4sh_weapon_motion_start(w, e, LOSE_MOTION);
    x->iint[4] = x->iint[3] = (s32)sm4sh_vl(w, g, c, 19, LOSE_LIFE);
    x->speed[0] = sm4sh_vl(w, g, c, 19, LOSE_VX) * (f32)x->lr;
    x->speed[1] = sm4sh_vl(w, g, c, 19, LOSE_VY);
    x->ifloat[1] = sm4sh_vl(w, g, c, 19, LOSE_GRAVITY);
    e->posture.pos = e->posture.pos_prev = v3(g->posture.pos.x, g->posture.pos.y + LOSE_DY, 0.0F);
}

// --- the phases (called from sm4sh_weapon.c) ---
void sm4sh_arti_act(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (x->created || x->removed || !d) return;
    e->posture.pos_prev = e->posture.pos;
    if (d->art == S4ART_HAT) {   // (gone with the copy)
        Entity *o = article_owner(w, e);
        if (!o || o->kind != SM_KIND_FIGHTER || !sm4sh_work_flag(w, o, 0x2000009Au)) {
            x->removed = 1;
            return;
        }
        x->frame += 1.0F;
        x->situation = 2;
        return;
    }
    if (d->art == S4ART_SPITSTAR && x->status == LOSE_STATUS) {   // the copy's lost star: its life, its fall
        if (++x->sint[0] >= x->iint[4] - 1) {   // (its life counts in the game's code, the probe's field holds 50: 49 records)
            x->removed = 1;
            return;
        }
        x->frame += 1.0F;
        x->speed[1] -= x->ifloat[1];
        return;
    }
    const Entity *v = rider_of(w, e);
    const s32 st = d->art == S4ART_SPITSTAR ? 0xE5 : 0xED;
    if (!v || sm4sh_cext(v)->status != st) {   // (the fighter left it: gone this tick)
        x->removed = 1;
        return;
    }
    if (d->art == S4ART_LAYEGG) {
        if (sm4sh_cext(v)->stop_victim > 0) return;   // (its fighter's stop holds its frame: sp_yoshi_n_egg_hit 492 .. 498 at 58, _jab 491 .. 494 at 57)
        x->frame += 1.0F;
        x->situation = x->frame == 1.0F ? 0 : 2;   // (the probe reads the ground on its second record alone: yoshi sp_n_egg 434)
        return;
    }
    sm4sh_weapon_advance(w, e);   // (its frame and its game script)
    {
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].damage = x->ifloat[0];
    }
}

void sm4sh_arti_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (x->removed || !d) return;
    if (d->art == S4ART_HAT) return;   // (placed at the tick's end: sm4sh_arti_collide)
    if (d->art == S4ART_SPITSTAR && x->status == LOSE_STATUS) {
        if (x->created) return;   // (its first record at the place it was made)
        e->posture.pos.x += x->speed[0];
        e->posture.pos.y += x->speed[1];
        return;
    }
    const Entity *v = rider_of(w, e);
    const s32 st = d->art == S4ART_SPITSTAR ? 0xE5 : 0xED;
    if (!v || sm4sh_cext(v)->status != st) {   // (its fighter left it in its move: gone before this tick's hits, kirby sp_n_spit 487)
        x->removed = 1;
        hitbox_clear_all(&e->hit);
        return;
    }
    if (d->art == S4ART_LAYEGG) return;   // (placed after its fighter's landing: sm4sh_arti_collide)
    e->posture.pos = v->posture.pos;
    const Sm4shExt *xv = sm4sh_cext(v);
    if (xv->status == 0xE5) x->speed[0] = xv->sf[0] * xv->sf[2], x->speed[1] = xv->sf[1] * xv->sf[2];
}

// The collide phase: the fighters' mains ran (a break out of the egg, a taunt's loss of the copy: gone this tick, yoshi sp_n_egg 519, kirby
// sp_n_copy_fox_appeal_lw 520), then the places that follow their fighter's landing or pose.
void sm4sh_arti_collide(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (!x->removed && d && !x->created) {
        const Entity *o = article_owner(w, e), *v = rider_of(w, e);
        bool gone = false;
        if (d->art == S4ART_HAT) gone = !o || o->kind != SM_KIND_FIGHTER || !sm4sh_work_flag(w, o, 0x2000009Au);
        else if (d->art == S4ART_LAYEGG) gone = !v || sm4sh_cext(v)->status != 0xED;
        if (gone) {
            x->removed = 1;
            hitbox_clear_all(&e->hit);
        }
    }
    if (!x->removed && d && d->art == S4ART_HAT) {
        const Entity *o = article_owner(w, e);
        if (o) hat_place(w, e, o);
        if (x->created) e->posture.pos_prev = e->posture.pos;
    }
    if (!x->removed && d && d->art == S4ART_LAYEGG) {   // (on its fighter as the fighter's landing left it: yoshi sp_n_egg 461)
        const Entity *v = rider_of(w, e);
        if (v) egg_place(e, v);
        if (x->created) e->posture.pos_prev = e->posture.pos;
    }
    x->created = 0;
}
