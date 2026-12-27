// sm4sh_item.c — Smash 4's item module (sm4sh_item.h; PB-W-S4-ITEMS, claims sm4sh.item.*).
//
// What the game's native item code does was read off the Cemu probe's item records (tests/sm4sh/item_*.txt; the probe's "items only S"
// switches every item but one off): each rule below names the recording and tick it was fitted on. The numbers the game keeps in its
// files are cited where a recorded number matched one (item_common_param.bin is 312 rows of 70 values; its rows are not in the kind
// order past the first ~20 kinds, so a row is named only where the recorded fall matched exactly one row's gravity and fall limit).
#include "sm4sh_item.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_fs.h"
#include "sm4sh_hit.h"
#include "sm4sh_msc.h"
#include "sm4sh_param.h"
#include "sm4sh_script.h"
#include "sm4sh_sound.h"
#include "sm4sh_status.h"
#include "sm_data.h"
#include "sm_sim.h"

// Mechakoopa (kind 141, claims sm4sh.koopajr.mechakoopa-*; sp_koopajr_lw): made 3.8 ahead of and 2 over Bowser Jr. at 1.7 a tick on, 0.04 less a tick,
// falling 0.1 a tick more (392 .. 397, the probe's state 9, motion 27); landed, it waits 29 ticks (state 11, motion 36: 398 .. 426), then walks 1.2 a
// tick (state 12, motion 51, its 24 frames looping: 427 ..). Its walk's box (2 %, the motion's game script from frame 6) hitting someone sends it up
// in its motion 1 (state 15: still through the hit's stop, then -0.4 / 2.8 / -1.4 the first step, 0.1 back and 0.2 less up a tick to -1.0, 0.1 more
// a tick past that, its depth 0.1 a tick back to 0: 512 .. 537); 22 frames in it goes off (state 7, motion 13 "born": 7 %, size 10), its frame
// held through the blast's stop and gone at its frame 2 (the script's IT_REMOVE: 538 .. 545)
#define MECHA_KIND 141
#define MECHA_GRAV 0.1F
#define MECHA_OUT_X 3.8F
#define MECHA_OUT_Y 2.0F
#define MECHA_FLY_VX 1.7F
#define MECHA_FLY_BRAKE 0.04F
#define MECHA_WAIT 29
#define MECHA_WALK 1.2F
#define MECHA_WALK_FRAMES 24.0F
#define MECHA_HOP_FRAMES 22
// Its walk's life (its turns counted), then it stands (status 14) and goes off: sp_koopajr_lw_shield, walked from 427, standing at 586, the blast
// at 645 (claim sm4sh.koopajr.mechakoopa-walk). At a floor's end it turns: it stands 7 ticks (status 13, 542 .. 548) and walks back from 549.
#define MECHA_LIFE 159
#define MECHA_FUSE 59
#define MECHA_TURN 7
enum { MECHA_ST_FLY = 9, MECHA_ST_WAIT = 11, MECHA_ST_WALK = 12, MECHA_ST_TURN = 13, MECHA_ST_FUSE = 14, MECHA_ST_HOP = 15 };
#define MECHA_M_FLY 0x91F1ED54u
#define MECHA_M_WAIT 0xB07D6772u
#define MECHA_M_WALK 0xEF3E3778u
#define MECHA_M_HOP 0x0BE545DEu

// --- the modelled kinds ------------------------------------------------------------------------------------------------------------
// kind, folder, family, switch, gravity, fall limit, ground point above the floor, bounce share (0 none), pickup box (left, right,
// bottom, top about its place), heal, throw speed multiplier. Fitted fall (claim sm4sh.item.fall): the first item of items_only_<S>
// from (41.79, 100) or (-62.45, 50), each tick's step.
typedef struct {
    s32 kind;
    const char *name;
    u8 family;
    s16 sw;
    f32 grav, fall_max, ground_dy, bounce_k;
    f32 heal;
    f32 throw_mul;
    f32 box_r;   // half width of its pickup box (its height: 2 x box_r about its place)
    f32 wait_dy; // where it lies over the floor once landed, when not its touch's place (0: the same)
    f32 hold[3]; // its place in its holder's hand joint's frame (fitted by least squares on the held records in Wait)
    const char *cat; // its model's folder under item/ (NULL: common; the presentation's only: sm4sh_item_model_cat)
    u8 heavy;        // carried in both hands (ItemHeavyPickup 0x8B: the crates, the barrel)
    u8 arm;          // held in the forearm's frame (Sm4shItemDef.hold_arm)
} ItemSpec;

static const ItemSpec kItems[] = {
    // Beam Sword (kind 47): 0.075 a tick to 2.0 (item_common_param row 37), its touch 3.2711 over the floor, no bounce (items_only_36 1012 .. 1074);
    // lying, its place settles to 8.035 over the floor over ten ticks (its landing animation: 5.11, 6.60, 2.83, 4.22, 6.05 .. 8.033; div sm4sh.item.land-anim)
    { 47, "beamsword", S4IT_SWING, 36, 0.075F, 2.0F, 3.2711F, 0.0F, 0.0F, 1.0F, 4.0F, 8.025F, { 0.2999F, 5.8190F, 0.0794F } },
    // Home-Run Bat (kind 51): 0.08 a tick (row 41: to 3.0), its place 8.32 over the floor, bounces 0.68 of the touch speed (item_bat_fox 1043 / 1044)
    // held 3.66 along RHaveN's y (item_bat_fox 1157 .. 1179 in Wait: 0.001 rms; through a swing the bat turns in the hand, divergence sm4sh.item.held-place)
    { 51, "homerunbat", S4IT_SWING, 40, 0.08F, 3.0F, 8.32F, 0.68F, 0.0F, 1.0F, 4.0F, 0.0F, { 0.2997F, 3.6602F, -0.0507F } },
    // Maxim Tomato (12), Heart Container (13), Food (14): eaten by the pickup (ItemLightEat's Consume_Item). The tomato falls 0.1 a tick to 1.8
    // and stands 2.2 over the floor, its first touch bouncing 0.5 (item_common_param row 13: rows 12 and 13 are the other kind.s), heals 50 (Fox from 50 to 0, item_tomato_fox
    // 1155); the Heart Container rises 1.5 first, falls 0.06 a tick to 0.4 (row 12), heals 100 (Tier 4: not eaten in a recording, divergence
    // sm4sh.item.heal-amounts); the food falls 0.1 a tick to 1.4, stands 0.5 under its place (row 14), heals 11 (item_food_fox 1155; the food's
    // other dishes' amounts are not recorded)
    { 12, "maximtomato", S4IT_EAT, 10, 0.1F, 1.8F, 2.2F, 0.5F, 50.0F, 1.0F, 3.0F },
    { 13, "heart", S4IT_EAT, 11, 0.06F, 0.4F, 3.0F, 0.0F, 100.0F, 1.0F, 3.0F },
    { 14, "tabemono", S4IT_EAT, 12, 0.1F, 1.4F, -0.5F, 0.0F, 11.0F, 1.0F, 3.0F },
    // Capsule (3): 0.074 a tick to 2.2, 2.4 over the floor, its first touch bounces 0.68 (row 3, its column 26; the demo's third item,
    // spawn_probe 2200 .. 2276: the touch at 2236, 1.496 up)
    { 3, "capsule", S4IT_CAPSULE, 4, 0.074F, 2.2F, 2.4F, 0.68F, 0.0F, 1.0F, 3.0F, 0.0F, { 0 }, "melee" },
    // Bob-omb (62): 0.074 a tick to 2.0, 3.9 over the floor (row 51; item_bombhei_fox 1011 .. 1109, states 10 / 11); its blast: sm4sh_item_collide
    // held: (4.013, -0.987, -1.983) in RArmJ's frame (item_bombhei_fox 1152 .. 1185, 0.0011 rms; in the hand's frame 0.79: the game holds the hand in
    // its grip pose, which the sim's hand joints do not take, so the forearm carries it; the Smart Bomb's alike)
    { 62, "bombhei", S4IT_BOMB, 46, 0.074F, 2.0F, 3.9F, 0.68F, 0.0F, 1.0F, 3.5F, 0.0F, { 4.013F, -0.987F, -1.983F }, NULL, 0, 1 },
    // Mechakoopa (141): Bowser Jr.'s down special's (sm4sh_item_mecha_generate), never the spawner's; its own rules (mecha_*), its model under item/etc
    { 141, "mechakoopa", S4IT_PLAIN, -1, MECHA_GRAV, 3.0F, 0.0F, 0.0F, 0.0F, 1.0F, 3.0F, 0.0F, { 0.0F, 0.0F, 0.0F }, "etc" },
    // Smart Bomb (74): 0.074 a tick to 2.2, 2.68 over the floor, its first touch bounces 0.68 (item_smartbomb_fox 1012 .. 1110)
    { 74, "smartbomb", S4IT_BOMB, 56, 0.074F, 2.2F, 2.68F, 0.68F, 0.0F, 1.0F, 3.5F, 0.0F, { 3.628F, -0.558F, -0.885F }, NULL, 0, 1 },   // (held: item_smartbomb_fox 1152 .. 1185, 0.0011)
    // Rolling Crate (4, item/melee/carrierbox): heavy. 0.2 a tick to 1.9, 9.41 over the floor, lands on its first touch (item_carrier_fox 1012 .. 1063)
    // held: its grip HaveN (0, -8.5, -7.5 under its top) on the holder's ThrowN, 0.0913 rms over 1153 .. 1222 (the frame is the holder's scaled one: / 1.08)
    { 4, "carrierbox", S4IT_PLAIN, 4, 0.2F, 1.9F, 9.40F, 0.5F, 0.0F, 1.0F, 9.0F, 0.0F, { -0.013F, 7.870F, 6.934F }, "melee", 1 },
    // Ray Gun (37): 0.09 a tick to 2.3, 1.55 over the floor, its first touch bounces 0.7 (item_raygun_fox 1012 .. 1102); the attack fires it
    // (ItemShoot 0x98: sm4sh_item_shoot) and the other throws throw it
    { 37, "raygun", S4IT_SHOOT, 31, 0.09F, 2.3F, 1.54F, 0.7F, 0.0F, 1.0F, 3.0F, 0.0F, { 0.3000F, 0.2611F, 2.4038F } },   // (held: item_raygun_fox 1160 .. 1500 in Wait, 0.0007 rms)
    // the Ray Gun's shot (38, raygunshot): made by the fire only (sm4sh_item_fire), its box the "throw" motion's (4 damage, size 2.2)
    { 38, "raygunshot", S4IT_SHOT, -1, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 2.2F },
};

#define ITEM_LIFE 1400              // item_game_param.bin [0]: ticks on the floor before it goes (spawn_probe 1058 -> 2457, 1538 -> 2937)
#define ITEM_BOUNCE_MIN 1.8F        // the least touch speed that bounces / stops a tick on the floor (claim sm4sh.item.touch)
#define ITEM_SPAWN_HIGH 100.0F      // the spawn's heights over the stage's floor (spawn_probe: 100 and 50)
#define ITEM_SPAWN_LOW 50.0F
#define BOMBHEI_STAND 180
#define BOMBHEI_WAKE 20
#define BOMBHEI_WALK 0.6F
#define BOMBHEI_WALK_MOTION 0xE1C5705Du   // its walk (motion 8; the name not known)
#define SMARTBOMB_HIT_VX 3.0025F
#define SMARTBOMB_HIT_MOTION 0xA808921Cu   // the Smart Bomb's motion after its throw has hit (its name not known)
// The Smart Bomb thrown and meeting nothing goes off SMARTBOMB_FUSE ticks after its throw where it is (still rising: item_catch_fox_a 1201 -> 1236, the
// probe's state 7, motion 1 "born" from frame 0) and its blast (that motion's game script: 2 a hit, its box growing 10 .. 32) stays SMARTBOMB_BLAST
// ticks, the bomb gone after (1476); claim sm4sh.item.smartbomb-blast
#define SMARTBOMB_FUSE 35
#define CAPSULE_LOST 61             // an opened capsule's lost ticks (sm4sh_item.c capsule_open)
#define SMARTBOMB_BLAST 240
#define ITEM_HAND_JOINT 25          // the holder's standard joint RHaveN (model.jtb entry 24)
// A gun's fire (claim sm4sh.item.shoot): the Ray Gun holds 16 shots (raygun/param.bin's last float; ItemModule 0x1A reads 16, 15, 14 before the
// three fires of item_raygun_fox 1190 / 1230 / 1270); its shot is born at the fire's frame (ItemShoot's frame 9) RAYGUN_SHOT_X ahead of the
// shooter and RAYGUN_SHOT_Y up (Fox's 12.5024, 8.4797 at 1199: the muzzle's place in the partial pose, which the sim does not play, taken as an
// offset in the shooter's size), flies RAYGUN_SHOT_SPEED a tick from the next tick in its born state (1), and on a hit is lost the tick after
// (1200), gone the next; a miss flies on to the blast line, lost on the tick it is past it (item_raygun_miss 1199 .. 1235: 241.1, gone 1236)
#define RAYGUN_AMMO 16
#define RAYGUN_SHOT_X 11.5763F     // (12.5024 / Fox's size 1.08)
#define RAYGUN_SHOT_Y 7.8516F      // (8.4797 / 1.08)
#define RAYGUN_SHOT_SPEED 5.0F
#define RAYGUN_FIRE_MOTION 0x2F11CED8u   // the gun's motion from the fire (motion 0: its frame 0 at 1199, 1239, 1279; the name not known)

// the spawner's interval by frequency (item_game_param.bin [0] .. [3]: 1400, 1000, 600, 360 ticks; very high: Tier 4, two thirds of high)
static const u16 kSpawnEvery[6] = { 0, 1400, 1000, 600, 360, 240 };

// --- the table (loader) --------------------------------------------------------------------------------------------------------------

static const u8 *be_at(const u8 *b, u32 n, u32 o) { return o + 4 <= n ? b + o : NULL; }

static void load_scripts(MatchAssets *a, Sm4shFs *fs, Sm4shItemDef *d)
{
    char path[96];
    snprintf(path, sizeof path, "animcmd/item/%s/motion.bin", d->name);
    u32 nm = 0;
    u8 *mt = sm4sh_fs_read(fs, path, &nm);
    u32 cnt = mt && nm >= 4 ? be_u32(mt) : 0;
    if (cnt > S4IT_MOTIONS) cnt = S4IT_MOTIONS;
    for (u32 k = 0; k < cnt && be_at(mt, nm, 4 + 4 * k); k++) d->motion_hash[k] = be_u32(mt + 4 + 4 * k);
    d->nmotions = (u8)cnt;
    free(mt);
    // the motions the item's code plays (motion.bin's hashes: CRC-32 of the name; 0x7DB90E13 is the one it lies in)
    static const struct { u32 hash; size_t off; } kNamed[] = {
        { 0x44E33BA2u, offsetof(Sm4shItemDef, m_born) },   // "born": the blast (a bomb's, a container's break: its game script holds the blast's box)
        { 0xFB50DF0Cu, offsetof(Sm4shItemDef, m_fall) },   // "fall"
        { 0x7DB90E13u, offsetof(Sm4shItemDef, m_wait) },
        { 0xD27EEA40u, offsetof(Sm4shItemDef, m_have) },   // "have"
        { 0x4F934137u, offsetof(Sm4shItemDef, m_throw) },  // "throw"
        { 0x404584AAu, offsetof(Sm4shItemDef, m_lost) },   // "lost"
    };
    for (u32 j = 0; j < SM_ARRAY_COUNT(kNamed); j++) *((s8 *)d + kNamed[j].off) = -1;
    for (u32 k = 0; k < cnt; k++)
        for (u32 j = 0; j < SM_ARRAY_COUNT(kNamed); j++)
            if (d->motion_hash[k] == kNamed[j].hash) *((s8 *)d + kNamed[j].off) = (s8)k;
    for (u32 k = 0; k < cnt && d->m_wait < 0; k++)   // (the ones with no such motion lie in "landing": the dolphin bomb's 9, spawn_probe 1538)
        if (d->motion_hash[k] == 0xEF3ACE15u) d->m_wait = (s8)k;
    static const char *const kCat[2] = { "game", "sound" };
    for (int ci = 0; ci < 2; ci++) {
        snprintf(path, sizeof path, "animcmd/item/%s/%s.bin", d->name, kCat[ci]);
        u32 ns = 0;
        u8 *sb = sm4sh_fs_read(fs, path, &ns);
        Sm4shAcmdFile af;
        if (sb && sm4sh_acmd_open(sb, ns, &af)) {
            ScriptId *dst = ci == 0 ? d->game : d->sound;
            for (u32 k = 0; k < cnt; k++) {
                const Script *sc = sm4sh_script_translate(&af, NULL, d->motion_hash[k], ci == 0 ? "weapon" : "weapon-sound", NULL);
                if (sc) dst[k] = match_assets_add_script(a, sc);
            }
        }
        free(sb);
    }
    d->blast = d->m_born >= 0 ? d->game[d->m_born] : 0;
}

// The spawn draw's weights: item_gen_param.bin group 10, rows {kind, 5000, weight, 1, 1} (the versus table; claim sm4sh.item.spawn-table)
static void load_weights(Sm4shFs *fs, Sm4shItemTable *t)
{
    u32 n = 0;
    u8 *b = sm4sh_fs_read(fs, "param/item/item_gen_param.bin", &n);
    Sm4shParams p;
    if (!b || !sm4sh_params_parse(b, n, &p)) {
        free(b);
        return;
    }
    // (the file's tenth group counting its empty head group, which sm4sh_params_parse drops: found by its shape, the longest group
    // of five-value rows, since a fixed index 10 was past the parsed groups and left every weight 0, so play spawned nothing)
    s32 gi = -1;
    for (u32 k = 0; k < p.ngroups; k++)
        if (p.g[k].per_entry == 5 && (gi < 0 || p.g[k].count > p.g[gi].count)) gi = (s32)k;
    if (gi >= 0) {
        const Sm4shParamGroup *g = &p.g[gi];
        for (s32 r = 0; r < g->count; r++) {
            s32 kind = (s32)g->v[r * 5].i, wgt = (s32)g->v[r * 5 + 2].i;
            for (u32 k = 0; k < t->ndefs; k++)
                if (t->def[k].kind == kind) t->def[k].gen_weight = (s16)wgt;
        }
    }
    sm4sh_params_free(&p);
    free(b);
}

bool sm4sh_items_build(MatchAssets *a, Sm4shFs *fs, const Stage *st, DataArena *arena, bool *have, u32 *word)
{
    *word = 0;
    if (!fs) return false;
    Sm4shItemTable *t = calloc(1, sizeof *t);
    t->magic = S4IT_TABLE_MAGIC;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kItems) && t->ndefs < S4IT_DEFS; i++) {
        const ItemSpec *s = &kItems[i];
        Sm4shItemDef *d = &t->def[t->ndefs];
        d->kind = s->kind;
        snprintf(d->name, sizeof d->name, "%s", s->name);
        d->family = s->family;
        d->swing_id = s->sw;
        d->grav = s->grav, d->fall_max = s->fall_max, d->ground_dy = s->ground_dy;
        d->bounce_k = s->bounce_k, d->bounce_min = ITEM_BOUNCE_MIN, d->bounce_once = s->bounce_k > 0.0F;
        d->wait_dy = s->wait_dy != 0.0F ? s->wait_dy : s->ground_dy;
        for (int k = 0; k < 3; k++) d->hold[k] = s->hold[k];
        d->heavy = s->heavy;
        d->hold_arm = s->arm;
        d->box[0] = -s->box_r, d->box[1] = s->box_r, d->box[2] = -s->box_r, d->box[3] = s->box_r;
        d->heal = s->heal;
        d->throw_mul = s->throw_mul;
        d->life = ITEM_LIFE;
        d->brake = s->family == S4IT_SWING ? 0.0001F : s->heavy ? 0.002F : 0.0025F;   // (item_sword_glide 1200 .., item_smartbomb_fox 1198 .., item_carrier_fox 1238 ..)
        d->face = s->kind == 14 ? 0 : s->kind == 13 ? -1 : 1;   // (the food is born facing 0, the Heart Container -1: item_food_fox, item_heart_fox 1011)
        d->born_vy = s->kind == 13 ? 1.5F : 0.0F;   // (the Heart Container rises first: 1.44, 1.38 .. a tick, item_heart_fox 1012)
        load_scripts(a, fs, d);
        if (!d->nmotions) continue;   // (not in this image)
        t->ndefs++;
    }
    load_weights(fs, t);
    for (u32 k = 0; k < t->ndefs; k++)
        if (t->def[k].family == S4IT_SHOT || t->def[k].kind == MECHA_KIND) t->def[k].gen_weight = 0;   // (a shot is made by its gun only, Mechakoopa by Bowser Jr.)
    // the spawn place (claim sm4sh.item.spawn-place, Tier 4): x within the stage's lowest wide floor's ends, 15 in from each, 100 or 50 over it
    f32 x0 = -60.0F, x1 = 60.0F, fy = 0.0F, best = 0.0F;
    for (s32 l = 0; st && l < st->nlines; l++) {
        if (st->lines[l].kind != SM_LINE_FLOOR) continue;
        for (s32 sg = 0; sg < stage_line_nsegs(st, l); sg++) {
            Vec2 p = stage_line_vert(st, l, sg), q = stage_line_vert(st, l, sg + 1);
            f32 wdt = sm_absf(q.x - p.x);
            if (wdt > best) best = wdt, x0 = p.x < q.x ? p.x : q.x, x1 = p.x < q.x ? q.x : p.x, fy = p.y > q.y ? p.y : q.y;
        }
    }
    t->spawn_x0 = x0 + 15.0F, t->spawn_x1 = x1 - 15.0F, t->spawn_y = fy;
    if (!t->ndefs) {
        free(t);
        return false;
    }
    if (!*have) {
        data_arena_init(arena, (u32)sizeof *t + 64);
        *have = true;
    }
    *word = data_arena_add(arena, t, (u32)sizeof *t);
    free(t);
    return *word != 0;
}

const char *sm4sh_item_model_cat(const char *name)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kItems); i++)
        if (!strcmp(kItems[i].name, name)) return kItems[i].cat ? kItems[i].cat : "common";
    return "common";
}

// --- the sim -------------------------------------------------------------------------------------------------------------------------

const Sm4shItemTable *sm4sh_item_table(const World *w)
{
    u32 addr = world_assets(w)->game_words[SM_GAME_SM4SH][SM4SH_WORD_ITEMS];
    if (!addr) return NULL;
    const Sm4shItemTable *t = (const Sm4shItemTable *)(const void *)data_ptr(world_data(w, SM_GAME_SM4SH), addr);
    return t && t->magic == S4IT_TABLE_MAGIC ? t : NULL;
}

const Sm4shItemDef *sm4sh_item_def(const World *w, const Entity *e)
{
    const Sm4shItemTable *t = sm4sh_item_table(w);
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    return t && x->mitem && x->def < t->ndefs ? &t->def[x->def] : NULL;
}

static const Sm4shItemDef *def_of_kind(const World *w, s32 kind, u32 *index)
{
    const Sm4shItemTable *t = sm4sh_item_table(w);
    for (u32 k = 0; t && k < t->ndefs; k++)
        if (t->def[k].kind == kind) {
            if (index) *index = k;
            return &t->def[k];
        }
    return NULL;
}

// The spawner's state (World.game_ext[SM_GAME_SM4SH] past the weapons' and items' serials): ticks to the next spawn
static s32 *spawn_timer(World *w) { return (s32 *)(void *)&w->game_ext[SM_GAME_SM4SH][8]; }

static Entity *holder_of(World *w, const Entity *e)
{
    Entity *o = article_owner(w, e);
    return o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH && sm4sh_cwext(e)->status == S4IT_ST_HAVE ? o : NULL;
}

// Whether an item has a sound script (its sounds' ends are emitted only then)
static bool item_sounds(const Sm4shItemDef *d)
{
    for (s32 k = 0; d && k < d->nmotions; k++)
        if (d->sound[k]) return true;
    return false;
}

// A motion of the item's: its frame from 0, its game script (a frame behind it, as a weapon's) and its sound script
static void item_motion(World *w, Entity *e, s32 motion)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shItemDef *d = sm4sh_item_def(w, e);
    x->motion = motion;
    x->frame = 0.0F;
    x->rate = 1.0F;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    // (the old motion's transient sounds end, as a fighter's and a weapon's do: Mechakoopa's walk loop, snd_se_Koopajr_Special_L02, played
    // again at each pass of its walk, stacked up before)
    // (not only while its sound thread runs: a script of one Transient_SE has ended by the next tick)
    if (item_sounds(d)) sm4sh_sound_motion(w, e);
    memset(&e->scripts[SM4SH_SOUND_THREAD], 0, sizeof e->scripts[SM4SH_SOUND_THREAD]);
    if (!d || motion < 0 || motion >= d->nmotions) return;
    if (d->game[motion]) {
        script_start(&e->scripts[0], d->game[motion], 1.0F, 0.0F, false);
        script_step(w, e, &e->scripts[0], 1.0F, -1.0F);
    }
    if (d->sound[motion]) {
        script_start(&e->scripts[SM4SH_SOUND_THREAD], d->sound[motion], 1.0F, 0.0F, false);
        script_step(w, e, &e->scripts[SM4SH_SOUND_THREAD], 1.0F, 0.0F);
    }
}

static void item_state(World *w, Entity *e, s32 status, s32 motion)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->prev_status = x->status;
    x->status = status;
    x->status_frame = 0.0F;
    hitbox_clear_all(&e->hit);
    if (motion >= 0) item_motion(w, e, motion);
}

static Entity *item_spawn_by(World *w, Entity *owner, s32 kind, Vec2 pos)
{
    u32 di = 0;
    const Sm4shItemDef *d = def_of_kind(w, kind, &di);
    if (!d) return NULL;
    u32 *serial = sm4sh_item_serial(w);
    Entity *e = article_spawn(w, &kSm4shGame, owner, kind, 1000u + (*serial)++, SM_ARTF_PIERCE);
    if (!e) return NULL;
    memset(e->game_ext, 0, sizeof e->game_ext);
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->magic = S4_WEAPON_MAGIC;
    x->mitem = 1;
    x->def = (u8)di;
    x->chr = 0;   // (not a weapon of a fighter's: sm4sh_weapon_def answers NULL for it)
    x->lr = d->face;
    x->situation = 2;
    x->status = x->prev_status = -1;
    x->next_status = -1;
    x->motion = -1;
    x->atk_mul = 1.0F;
    x->move = -2;   // (an item's hit is no fighter's move: no staleness)
    x->stuck_vic = -1;
    x->rider = -1;
    x->drop_to = -1;
    e->posture.facing = x->lr;
    e->posture.pos = e->posture.pos_prev = v3(pos.x, pos.y, 0.0F);
    e->situation = SM_AIR;
    for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
    // born: one tick where it appears, no motion (the probe's motion -1; spawn_probe 970), then it falls
    x->status = S4IT_ST_BORN;
    if (kind == 62) {   // (the Bob-omb is born falling, its appear motion (5) held at frame 1: item_bombhei_fox 1011 .. 1109, state 10)
        x->status = S4IT_ST_BOMB_FALL;
        x->motion = 5;
        x->frame = 1.0F;
        x->rate = 0.0F;
    }
    if (d->family == S4IT_SHOOT) x->iint[8] = RAYGUN_AMMO;   // (its shots left: ItemModule 0x1A)
    x->created = 1;
    return e;
}

Entity *sm4sh_item_spawn(World *w, s32 kind, Vec2 pos) { return item_spawn_by(w, NULL, kind, pos); }

// --- Mechakoopa (MECHA_*: its numbers and their recording) ---------------------------------------------------------------------------

static s32 motion_of(const Sm4shItemDef *d, u32 hash)
{
    for (u32 k = 0; k < d->nmotions; k++)
        if (d->motion_hash[k] == hash) return (s32)k;
    return -1;
}

bool sm4sh_item_mecha_generate(World *w, Entity *owner, s32 article)
{
    const Sm4shChar *c = owner && owner->kind == SM_KIND_FIGHTER ? sm4sh_char(w, owner) : NULL;
    if (article != 8 || !c || strcmp(c->base.name, "koopajr") != 0) return false;
    const f32 lr = owner->posture.facing < 0 ? -1.0F : 1.0F;
    Entity *e = item_spawn_by(w, owner, MECHA_KIND, (Vec2){ owner->posture.pos.x + MECHA_OUT_X * lr, owner->posture.pos.y + MECHA_OUT_Y });
    if (!e) return true;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shItemDef *d = sm4sh_item_def(w, e);
    x->lr = (s8)lr;
    e->posture.facing = x->lr;
    x->status = MECHA_ST_FLY;
    item_motion(w, e, motion_of(d, MECHA_M_FLY));
    x->speed[0] = MECHA_FLY_VX * lr;
    x->speed[1] = 0.0F;
    return true;
}

// Its tick (act): the frame, the wait's end, the walk's loop and life, the hop's step and its blast. Its walk's step is in mecha_move.
static void mecha_act(World *w, Entity *e, const Sm4shItemDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    // (its walk's life counts on through a shield's stop and its turns: 427 .. 586 with two stops of 4 and a turn of 7)
    if ((x->status == MECHA_ST_WALK || x->status == MECHA_ST_TURN) && ++x->iint[4] >= MECHA_LIFE) {
        x->stop = 0;
        item_state(w, e, MECHA_ST_FUSE, motion_of(d, MECHA_M_WAIT));
        return;
    }
    if (x->stop > 0 && --x->stop > 0) return;   // (a hit's stop: its frame and place hold, 512 .. 516, 538 .. 544)
    x->frame += x->rate;
    x->status_frame += 1.0F;
    switch (x->status) {
    case MECHA_ST_WAIT:
        if (x->status_frame >= (f32)MECHA_WAIT) {
            item_state(w, e, MECHA_ST_WALK, motion_of(d, MECHA_M_WALK));
            x->situation = 0;
            x->iint[4] = 0;
            return;
        }
        break;
    case MECHA_ST_TURN:
        if (x->status_frame >= (f32)MECHA_TURN) {   // (it walks back: the turned walk's first tick stands, 549)
            x->lr = (s8)-x->lr;
            e->posture.facing = x->lr;
            const s32 left = x->iint[4];
            item_state(w, e, MECHA_ST_WALK, motion_of(d, MECHA_M_WALK));
            x->iint[4] = left;
            return;
        }
        break;
    case MECHA_ST_FUSE:
        if (x->status_frame >= (f32)MECHA_FUSE && d->m_born >= 0) {
            item_state(w, e, S4IT_ST_BLAST, d->m_born);
            return;
        }
        break;
    case MECHA_ST_WALK:
        if (x->frame >= MECHA_WALK_FRAMES) {   // (its loop: frame 23 -> 0, its script again, 450 / 451)
            item_motion(w, e, x->motion);
            return;
        }
        break;
    case MECHA_ST_HOP: {
        const s32 k = (s32)x->status_frame;   // (1 the first step: 517)
        f32 vy = 2.8F - 0.2F * (f32)(k - 1);
        if (vy < -1.0F) vy = -1.0F - 0.1F * (f32)(k - 20);
        e->posture.pos.x += (k == 1 ? -0.4F : -0.1F) * (f32)x->lr;
        e->posture.pos.y += vy;
        e->posture.pos.z = k == 1 ? -1.4F : e->posture.pos.z < -0.05F ? e->posture.pos.z + 0.1F : 0.0F;
        e->kin.ch[KIN_SELF] = v3((k == 1 ? -0.4F : -0.1F) * (f32)x->lr, vy, 0.0F);
        if (x->status_frame >= (f32)MECHA_HOP_FRAMES && d->m_born >= 0) {   // (it goes off where this step left it: 538)
            item_state(w, e, S4IT_ST_BLAST, d->m_born);
            return;
        }
        break;
    }
    case S4IT_ST_BLAST:
        if (x->frame >= 2.0F) {   // (its script's IT_REMOVE: gone at frame 2, 546)
            x->removed = 1;
            return;
        }
        break;
    default: break;
    }
    script_step(w, e, &e->scripts[SM4SH_SOUND_THREAD], x->rate, x->frame);
    script_step(w, e, &e->scripts[0], x->rate, x->frame - x->rate);
}

// Its step: the throw's flight (its x speed braking, gravity) and the walk, which falls off a floor's end (Tier 4: unrecorded)
static void mecha_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->created || x->stop > 0) return;
    if (x->status == MECHA_ST_WALK && x->status_frame > 0.0F) {   // (from its second tick: 427 still, 428 1.2 on)
        const f32 vx = MECHA_WALK * (f32)x->lr;
        e->posture.pos.x += vx;
        e->kin.ch[KIN_SELF] = v3(vx, 0.0F, 0.0F);
        f32 fy = 0.0F;
        const Vec2 a = { e->posture.pos.x, e->posture.pos.y + 0.5F }, b = { e->posture.pos.x, e->posture.pos.y - 0.5F };
        if (!sm4sh_weapon_floor_cross(w, a, b, &fy)) {
            x->status = MECHA_ST_FLY, x->status_frame = 0.0F, x->situation = 2;
            x->speed[0] = 0.0F, x->speed[1] = 0.0F;
            return;
        }
        // the next step off the floor's end: it turns there (sp_koopajr_lw_shield 542 at 85.45 on Final Destination, whose end is under 86.65)
        const Vec2 na = { e->posture.pos.x + vx, e->posture.pos.y + 0.5F }, nb = { e->posture.pos.x + vx, e->posture.pos.y - 0.5F };
        if (!sm4sh_weapon_floor_cross(w, na, nb, &fy)) {
            const Sm4shItemDef *d = sm4sh_item_def(w, e);
            const s32 left = x->iint[4];
            item_state(w, e, MECHA_ST_TURN, motion_of(d, MECHA_M_WAIT));
            x->iint[4] = left;
        }
        return;
    }
    if (x->status != MECHA_ST_FLY) return;
    if (x->speed[0] > 0.0F) x->speed[0] = x->speed[0] > MECHA_FLY_BRAKE ? x->speed[0] - MECHA_FLY_BRAKE : 0.0F;
    else if (x->speed[0] < 0.0F) x->speed[0] = x->speed[0] < -MECHA_FLY_BRAKE ? x->speed[0] + MECHA_FLY_BRAKE : 0.0F;
    x->speed[1] -= MECHA_GRAV;
    const f32 fall_max = sm4sh_item_def(w, e)->fall_max;
    if (x->speed[1] < -fall_max) x->speed[1] = -fall_max;
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
}

// Its landing (the flight's step crossing a floor: on it, 0.01 over, waiting: 398) and the blast line
static void mecha_collide(World *w, Entity *e, const Sm4shItemDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) {
        x->removed = 1;
        return;
    }
    if (x->status != MECHA_ST_FLY || x->stop > 0) return;
    const Vec3 p0 = e->posture.pos_prev, p1 = e->posture.pos;
    f32 fy = 0.0F;
    if (!(p1.y < p0.y) || !sm4sh_weapon_floor_cross(w, (Vec2){ p0.x, p0.y + 0.5F }, (Vec2){ p1.x, p1.y - 0.02F }, &fy)) return;
    e->posture.pos.y = fy + 0.01F;
    x->speed[0] = x->speed[1] = 0.0F;
    item_state(w, e, MECHA_ST_WAIT, motion_of(d, MECHA_M_WAIT));
    x->situation = 0;
}

// Its walk's box hit someone: up it goes (the hop), its stop the hit's hitlag; the blast's hit holds its frame for that hit's
static void mecha_resolve(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shItemDef *d = sm4sh_item_def(w, e);
    const s32 me = entity_index(w, e);
    s32 lag = -1;
    for (u32 i = 0; i < w->hitlog.n; i++)
        if (w->hitlog.ev[i].attacker == me && w->hitlog.ev[i].kind == SM_HEV_DAMAGE && w->hitlog.ev[i].hitlag > lag) lag = w->hitlog.ev[i].hitlag;
    if (lag < 0) {
        // a shield stops it (the box's own hitlag) and it walks on: it is set off by a fighter's damage alone (sp_koopajr_lw_shield 508: Fox's
        // shield, its walk held 509 .. 512, then on through him; the blast at its life's end; claim sm4sh.koopajr.mechakoopa-contact)
        for (u32 i = 0; i < w->hitlog.n; i++) {
            const HitEvent *ev = &w->hitlog.ev[i];
            if (ev->attacker != me || ev->kind != SM_HEV_SHIELD || ev->hitbox < 0) continue;
            const Hitbox *hb = &e->hit.hb[ev->hitbox];
            const s32 l = sm4sh_hitlag_frames(w, sm4sh_stale_damage(w, e, hb), hb->hitlag_mul);
            if (l > lag) lag = l;
        }
        if (lag >= 0) x->stop = (u8)lag;
        return;
    }
    if (x->status == MECHA_ST_WALK) {
        item_state(w, e, MECHA_ST_HOP, motion_of(d, MECHA_M_HOP));
        x->situation = 2;
    }
    x->stop = (u8)lag;
}

void sm4sh_item_spawner(World *w)
{
    const Sm4shItemTable *t = sm4sh_item_table(w);
    if (!t) return;
    ItemSpawnFeed f;
    if (w->nentities > 0 && oracle(w, &w->entities[0], "item.spawn", &f, sizeof f)) {
        const Sm4shItemDef *fd = f.kind >= 0 ? def_of_kind(w, f.kind, NULL) : NULL;
        if (fd && fd->family == S4IT_SHOT) return;   // (a gun's shot is its gun's: sm4sh_item_fire)
        if (f.kind >= 0 && !sm4sh_item_spawn(w, f.kind, (Vec2){ f.x, f.y }) && !fd)
            (*sm4sh_item_serial(w))++;   // (a kind the module does not make takes its number all the same: the later ones keep the trace's)
        return;
    }
    u8 fq = w->rules.items;
    if (!fq || fq > 5) return;
    if (w->go_tick && w->tick < w->go_tick) return;   // (none before the countdown's GO)
    s32 *timer = spawn_timer(w);
    s32 every = kSpawnEvery[fq];
    if (*timer <= 0 || *timer > every) {   // (the first wait from the start, and after a change of the frequency)
        *timer = every / 2 + (s32)rng_gameplay(w, -1, "item_wait", (u32)(every / 2 + 1));
        return;
    }
    if (--*timer > 0) return;
    *timer = every / 2 + (s32)rng_gameplay(w, -1, "item_wait", (u32)(every / 2 + 1));
    u32 total = 0;
    for (u32 k = 0; k < t->ndefs; k++) total += t->def[k].gen_weight > 0 ? (u32)t->def[k].gen_weight : 0u;
    if (!total) return;
    u32 r = rng_gameplay(w, -1, "item_kind", total);
    const Sm4shItemDef *d = NULL;
    for (u32 k = 0; k < t->ndefs && !d; k++) {
        u32 wgt = t->def[k].gen_weight > 0 ? (u32)t->def[k].gen_weight : 0u;
        if (r < wgt) d = &t->def[k];
        else r -= wgt;
    }
    if (!d) return;
    f32 u = (f32)rng_gameplay(w, -1, "item_x", 4096u) / 4096.0F;
    f32 y = t->spawn_y + (rng_gameplay(w, -1, "item_y", 2u) ? ITEM_SPAWN_HIGH : ITEM_SPAWN_LOW);
    sm4sh_item_spawn(w, d->kind, (Vec2){ t->spawn_x0 + (t->spawn_x1 - t->spawn_x0) * u, y });
}

// --- the item's tick ------------------------------------------------------------------------------------------------------------------

// A thrown item's box hits for its script's damage plus 3 x the speed of its step less 0.4 (Brawl's rule, Peach's turnip's: claim
// sm4sh.peach.turnip-damage): the Beam Sword thrown into Mario 5 + 3 x 3.3851 - 0.4 = 14.7556, the Bob-omb's blast 25 + 3 x 2.3950 - 0.4 =
// 31.785 (item_sword_smash 1197, item_bombhei_fox 1198; claim sm4sh.item.throw-damage). The script's damage is kept in the instance floats.
static void item_box_damage_v(Entity *e, f32 vx, f32 vy)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const f32 v = sm_sqrtf(vx * vx + vy * vy);
    for (u32 i = 0; i < SM_HITBOXES && i < 8; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) {
            x->ifloat[i] = 0.0F;
            continue;
        }
        if (x->ifloat[i] <= 0.0F) x->ifloat[i] = hb->damage;
        hb->damage = x->ifloat[i] + 3.0F * v - 0.4F;
    }
}
static void item_box_damage(World *w, Entity *e)
{
    (void)w;
    item_box_damage_v(e, sm4sh_wext(e)->speed[0], sm4sh_wext(e)->speed[1]);
}

static void heal(Entity *f, f32 amount)
{
    f->fighter.percent -= amount;
    if (f->fighter.percent < 0.0F) f->fighter.percent = 0.0F;
}

void sm4sh_item_act(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shItemDef *d = sm4sh_item_def(w, e);
    if (x->removed) return;
    if (x->created) return;   // (its first tick's state is the one it was made in)
    e->posture.pos_prev = e->posture.pos;
    if (!d) {
        x->removed = 1;
        return;
    }
    if (d->kind == MECHA_KIND) {
        mecha_act(w, e, d);
        return;
    }
    if (x->status == S4IT_ST_LOST && d->family == S4IT_CAPSULE && ++x->iint[9] < CAPSULE_LOST) {   // an opened capsule's shell lies on a while
        x->frame += x->rate;
        if (x->iint[9] == 1) {   // (its one step after the opening: -2.703 -> -2.993, 11.678 -> 13.059, then still)
            x->speed[1] -= d->grav;
            e->posture.pos.x += x->speed[0];
            e->posture.pos.y += x->speed[1];
        }
        return;
    }
    if (x->status == S4IT_ST_LOST) {   // its last tick is over
        x->removed = 1;
        return;
    }
    if (d->family == S4IT_SHOT) {   // a gun's shot: in flight in its born state; lost the tick after a hit (it still moves that tick)
        x->frame += x->rate;
        x->status_frame += 1.0F;
        if (x->iint[8]) {
            item_state(w, e, S4IT_ST_LOST, -1);   // (its motion's frame counts on: item_raygun_fox 1200 frame 1)
            return;
        }
        script_step(w, e, &e->scripts[SM4SH_SOUND_THREAD], x->rate, x->frame);
        script_step(w, e, &e->scripts[0], x->rate, x->frame);
        return;
    }
    if (x->status == S4IT_ST_BORN) {   // after its tick where it appeared it falls (spawn_probe 971: state 3, the fall motion)
        item_state(w, e, S4IT_ST_FALL, d->m_fall);
        x->speed[0] = 0.0F;
        x->speed[1] = d->born_vy;
        return;
    }
    if (x->status == S4IT_ST_HAVE && !holder_of(w, e)) {   // (its holder gone: it falls from where it was)
        item_state(w, e, S4IT_ST_FALL, d->m_fall);
        x->speed[0] = x->speed[1] = 0.0F;
    }
    if (x->stop > 0) {   // a hit's stop: its motion holds (a heavy one's runs again on the stop's last tick: item_carrier_fox 1238)
        x->stop--;
        if (x->stop > 0 || !d->heavy) return;
    }
    if (x->status == S4IT_ST_HAVE) {   // (in a hand its motion holds through its holder's hit stop: item_bat_fox 1183 .. 1189, frame 32)
        Entity *o = holder_of(w, e);
        if (o && sm4sh_cext(o)->stopped) return;
    }
    if (d->heavy && x->status == S4IT_ST_WAIT && x->motion != d->m_wait && d->m_wait >= 0) {   // (the landing's or the roll's end's next tick)
        item_motion(w, e, d->m_wait);
        x->iint[4]++;   // (its life counts from the landing: the Rolling Crate landed at 1063 is lost at 2462, item_carrier_survey)
        return;
    }
    x->frame += x->rate;
    x->status_frame += 1.0F;
    if (d->kind == 74 && x->status == S4IT_ST_BLAST && x->status_frame >= (f32)SMARTBOMB_BLAST) {   // (the Smart Bomb's blast is over: gone)
        x->removed = 1;
        return;
    }
    if (d->kind == 62 && x->status == S4IT_ST_BOMB_STAND) {
        // the Bob-omb stands BOMBHEI_STAND ticks (its appear motion held), plays its wait motion BOMBHEI_WAKE, then walks toward the nearest fighter (state 4, its
        // walk motion at two frames a tick, 0.6 a tick from the next) and goes off on what it meets (item_bombhei_walk 1109, 1289, 1309 .. 1330;
        // claim sm4sh.item.bombhei-walk)
        if (x->status_frame == (f32)BOMBHEI_STAND && d->m_wait >= 0) item_motion(w, e, d->m_wait);
        if (x->status_frame >= (f32)(BOMBHEI_STAND + BOMBHEI_WAKE)) {
            item_state(w, e, S4IT_ST_WAIT, -1);
            for (u32 k = 0; k < d->nmotions; k++)
                if (d->motion_hash[k] == BOMBHEI_WALK_MOTION) item_motion(w, e, (s32)k);
            x->rate = 2.0F;
            x->iint[6] = 1;
            x->iint[4] = 0;
            // (toward the nearest fighter: Fox both times, +x from 41.79 to his 60, item_bombhei_walk 1309; -x from 7.34 to his 0,
            // item_bombhei_walk2 1987; Tier 4, two samples)
            f32 best = 1e30F;
            for (s32 i = 0; i < w->nentities; i++) {
                const Entity *v = &w->entities[i];
                if (v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_SM4SH) continue;
                const f32 dx = v->posture.pos.x - e->posture.pos.x;
                if (sm_absf(dx) < best && dx != 0.0F) best = sm_absf(dx), x->lr = dx < 0.0F ? -1 : 1;
            }
            e->posture.facing = x->lr;
            return;
        }
    }
    if (x->status == S4IT_ST_WAIT && ++x->iint[4] >= d->life - 1) {   // its life on the floor: the last record lost (spawn_probe 2457)
        item_state(w, e, S4IT_ST_LOST, d->m_lost);   // (in its "lost" motion from frame 0, off the floor: item_carrier_survey 2462)
        x->situation = 2;
        return;
    }
    script_step(w, e, &e->scripts[SM4SH_SOUND_THREAD], x->rate, x->frame);
    script_step(w, e, &e->scripts[0], x->rate, x->frame - x->rate);
}

// Its place in its holder's hand: the holder's RHaveN as the holder's pose has it this tick (a heavy item's: ThrowN, both hands' carry,
// item_carrier_fox 1153 .. 1222 to 0.09 rms)
static void hold_place(World *w, Entity *e, Entity *o)
{
    e->posture.pos = o->posture.pos;
    const Sm4shItemDef *d = sm4sh_item_def(w, e);
    const Sm4shChar *c = o->kind == SM_KIND_FIGHTER ? sm4sh_char(w, o) : NULL;
    s16 b = d && d->heavy ? (c ? c->throw_node : -1) : sm4sh_item_hand_bone(w, o);
    for (int up = 0; d && d->hold_arm && c && up < 2 && b >= 0 && b < (s16)c->skel.njoints; up++) b = c->skel.parent[b];   // (RHaveN -> RHandN -> RArmJ)
    if (b >= 0) {
        Mat43 om[SM_MAX_BONES];
        u32 nb = sm4sh_pose_world(w, o, om);
        if ((u32)b < nb) {   // (the hand's place, its depth too, plus the item's offset in the hand's frame: item_food_fox 1152 .. 1154, item_bat_fox 1157)
            const Mat43 *m = &om[b];
            Vec3 p = v3(m->m[3][0], m->m[3][1], m->m[3][2]);
            for (int r = 0; d && r < 3; r++) p.x += m->m[r][0] * d->hold[r], p.y += m->m[r][1] * d->hold[r], p.z += m->m[r][2] * d->hold[r];
            e->posture.pos = p;
        }
    }
    // (it keeps the facing it lay with: the food's 0 in Fox's hand, item_food_fox 1152; the throw takes the thrower's)
}

// A heavy item lying on the floor is pushed by a grounded fighter whose jostle box (Sm4shExt.jbox) comes within HEAVY_HALF of its place:
// 0.3 a tick away from the fighter, and in depth toward 1.4 on the fighter's far side at 0.4 a tick, back to 0 by 0.1 a tick out of contact;
// the fighter is not pushed (item_carrier_fox 1119 .. 1128: Fox walking up to the crate, 9.336 apart pushes, 9.54 does not; 1129 .. 1142 the
// depth's return; claim sm4sh.item.heavy-push)
#define HEAVY_HALF 7.5F
#define HEAVY_ROLL_BRAKE 0.004F
#define HEAVY_ROLL_MIN 0.15F
#define ITEM_LAND_SLIDE 0.4F
#define ITEM_SLIDE_BRAKE 0.03F
#define ITEM_THROW_BOUNCE 2.8F
#define HEAVY_PUSH 0.3F
static void heavy_push(World *w, Entity *e)
{
    Vec3 *p = &e->posture.pos;
    s32 dir = 0;
    for (s32 i = 0; i < w->nentities && !dir; i++) {
        const Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_SM4SH || f->situation != SM_GROUND) continue;
        if (sm4sh_cext(f)->status == S4ST_ITEM_HEAVY_PICKUP) continue;   // (the pickup does not push it: item_carrier_fox 1150 .. 1151)
        const Sm4shExt *fx = sm4sh_cext(f);
        if (f->posture.pos.x + fx->jbox[1] > p->x - HEAVY_HALF && f->posture.pos.x + fx->jbox[0] < p->x + HEAVY_HALF)
            dir = p->x < f->posture.pos.x ? -1 : 1;
    }
    if (dir) {
        p->x += HEAVY_PUSH * (f32)dir;
        const f32 tz = 1.4F * (f32)dir;
        p->z = p->z < tz ? (p->z + 0.4F < tz ? p->z + 0.4F : tz) : (p->z - 0.4F > tz ? p->z - 0.4F : tz);
    } else if (p->z != 0.0F) {
        p->z = p->z > 0.0F ? (p->z > 0.1F ? p->z - 0.1F : 0.0F) : (p->z < -0.1F ? p->z + 0.1F : 0.0F);
    }
}

void sm4sh_item_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shItemDef *d = sm4sh_item_def(w, e);
    if (x->removed || !d) return;
    if (d->kind == MECHA_KIND) {
        mecha_move(w, e);
        return;
    }
    if ((x->status == S4IT_ST_ROLL || (x->status == S4IT_ST_WAIT && x->speed[0] != 0.0F)) && !x->created && x->stop <= 0) {
        // a thrown heavy item rolls on from its landing, its x speed falling by 0.004 a tick; under 0.15 it lies (state 4, its throw motion that tick)
        // and slides on to a stop (item_carrier_fox 1268 .. 1409 .. 1446; claim sm4sh.item.heavy-roll)
        const f32 br = d->heavy ? HEAVY_ROLL_BRAKE : ITEM_SLIDE_BRAKE;
        const f32 sp = sm_absf(x->speed[0]) > br ? sm_absf(x->speed[0]) - br : 0.0F;
        x->speed[0] = x->speed[0] < 0.0F ? -sp : sp;
        if (x->status == S4IT_ST_ROLL && sp < HEAVY_ROLL_MIN) {
            x->prev_status = x->status;
            x->status = S4IT_ST_WAIT;
            x->status_frame = 0.0F;
            x->iint[4] = 0;
            hitbox_clear_all(&e->hit);
        }
        e->posture.pos.x += x->speed[0];
        e->kin.ch[KIN_SELF] = v3(x->speed[0], 0.0F, 0.0F);
        // past its floor's end it falls, keeping its x speed (claim sm4sh.item.roll-off, Tier 4: unrecorded); before, it rolled on in the air
        // past the blast line (FUZZ-NEW, the pickup family's obj_off_blast: the Rolling Crate thrown toward an edge)
        f32 fy = 0.0F;
        const f32 gy = e->posture.pos.y - d->wait_dy;
        if (!sm4sh_weapon_floor_cross(w, (Vec2){ e->posture.pos.x, gy + 0.5F }, (Vec2){ e->posture.pos.x, gy - 0.5F }, &fy)) {
            x->prev_status = x->status;
            x->status = S4IT_ST_FALL, x->status_frame = 0.0F, x->situation = 2;
            x->speed[1] = 0.0F;
            hitbox_clear_all(&e->hit);
        }
        return;
    }
    if (d->heavy && x->status == S4IT_ST_WAIT && !x->created) heavy_push(w, e);
    if (x->status == S4IT_ST_HAVE) {
        Entity *o = holder_of(w, e);
        if (o) hold_place(w, e, o);
        if (x->created) e->posture.pos_prev = e->posture.pos;
        return;
    }
    if (d->family == S4IT_SHOT && x->sint[1]) {   // its birth tick: at the shooter's place after the shooter's move, plus the offset
        Entity *o = article_owner(w, e);              // (the dash's fire: Fox 63.18 + 12.39 at 1329, item_raygun_miss)
        x->sint[1] = 0;
        if (o) e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + x->sfloat[0], o->posture.pos.y + x->sfloat[1], 0.0F);
        return;
    }
    if (x->created || x->stop > 0) return;
    if (d->family == S4IT_SHOT) {   // (straight, no gravity; on its lost tick too: item_raygun_fox 1200, 35.92 -> 30.92)
        e->posture.pos.x += x->speed[0];
        e->kin.ch[KIN_SELF] = v3(x->speed[0], 0.0F, 0.0F);
        return;
    }
    if (x->status == S4IT_ST_THROW && x->sint[1]) {   // the throw's tick: at the thrower's place after the thrower's move, plus the offset
        Entity *o = article_owner(w, e);
        x->sint[1] = 0;
        if (o) e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + x->sfloat[0] * (f32)x->lr, o->posture.pos.y + x->sfloat[1], 0.0F);
    }
    if (d->kind == 62 && x->status == S4IT_ST_WAIT && x->iint[6] && x->status_frame > 0.0F) {   // the Bob-omb's walk (from its second tick)
        const f32 vx = BOMBHEI_WALK * (f32)x->lr;
        e->posture.pos.x += vx;
        e->kin.ch[KIN_SELF] = v3(vx, 0.0F, 0.0F);
        // at its floor's end it turns, as Mechakoopa does (its data has a 'turn' motion; the turn itself is unrecorded: claim
        // sm4sh.item.bombhei-edge, Tier 4); with no floor under it (a platform gone) it falls and walks on where it lands. Before, it walked
        // on in the air past the blast line (FUZZ-NEW, the pickup family's obj_off_blast)
        f32 fy = 0.0F;
        const f32 gy = e->posture.pos.y - d->wait_dy;
        if (!sm4sh_weapon_floor_cross(w, (Vec2){ e->posture.pos.x, gy + 0.5F }, (Vec2){ e->posture.pos.x, gy - 0.5F }, &fy)) {
            x->status = S4IT_ST_FALL, x->status_frame = 0.0F, x->situation = 2;
            x->speed[0] = 0.0F, x->speed[1] = 0.0F;
        } else if (!sm4sh_weapon_floor_cross(w, (Vec2){ e->posture.pos.x + vx, gy + 0.5F }, (Vec2){ e->posture.pos.x + vx, gy - 0.5F }, &fy)) {
            x->lr = -x->lr;
            e->posture.facing = x->lr;
        }
        return;
    }
    if (x->status != S4IT_ST_FALL && x->status != S4IT_ST_THROW && x->status != S4IT_ST_BOMB_FALL) return;
    // its fall: gravity, the limit, then the step (spawn_probe 971 ..: -0.1, -0.2 .. -2.3)
    x->speed[1] -= d->grav;
    if (x->speed[1] < -d->fall_max) x->speed[1] = -d->fall_max;
    if (x->status == S4IT_ST_THROW) {   // a thrown item's x speed brakes before the step (claim sm4sh.item.throw-speed)
        if (x->speed[0] > 0.0F) x->speed[0] = x->speed[0] > d->brake ? x->speed[0] - d->brake : 0.0F;
        else if (x->speed[0] < 0.0F) x->speed[0] = x->speed[0] < -d->brake ? x->speed[0] + d->brake : 0.0F;
    }
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    if (x->status == S4IT_ST_THROW) item_box_damage(w, e);
}

// On the floor (claims sm4sh.item.touch, sm4sh.item.bounce): the step that crosses one puts the item at its ground point over it. A
// touch at a speed of ITEM_BOUNCE_MIN or more stays a tick in the fall and leaves at bounce_k of that speed (the balls' and the bat's
// first touch: 0.75, 0.68; the others' 0, landing the next tick: items_only_36 1073 / 1074); a slower one lands at once (1058).
void sm4sh_item_collide(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shItemDef *d = sm4sh_item_def(w, e);
    if (x->removed || !d) return;
    if (x->created) {
        x->created = 0;
        return;
    }
    if (d->kind == MECHA_KIND) {
        mecha_collide(w, e, d);
        return;
    }
    if (x->status == S4IT_ST_BLAST && d->family == S4IT_CAPSULE) {   // the capsule's opening tick is over: lost, its last step (item_capsule_throw 2376)
        item_state(w, e, S4IT_ST_LOST, d->m_lost);
        return;
    }
    if (x->status == S4IT_ST_BLAST && d->kind != 74) {   // the blast's tick is over: lost (item_bombhei_fox 1199)
        item_state(w, e, S4IT_ST_LOST, d->m_lost);
        return;
    }
    if (d->kind == 74 && x->status == S4IT_ST_THROW && !x->iint[5] && x->status_frame >= (f32)SMARTBOMB_FUSE && d->m_born >= 0) {
        item_state(w, e, S4IT_ST_BLAST, d->m_born);   // (after this tick's step: 77.762 -> 78.055 at 1236, then still)
        x->speed[0] = x->speed[1] = 0.0F;
        e->art.credit = -1;
        return;
    }
    if (d->family == S4IT_SHOT) {   // a shot past the blast line is lost on that tick (item_raygun_miss 1235)
        if (x->status != S4IT_ST_LOST && sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) {
            item_state(w, e, S4IT_ST_LOST, -1);
        }
        return;
    }
    const bool walking = d->kind == 62 && x->status == S4IT_ST_WAIT && x->iint[6];
    if (x->status != S4IT_ST_FALL && x->status != S4IT_ST_THROW && x->status != S4IT_ST_BOMB_FALL && !walking) return;
    if (x->stop > 0) return;
    Vec3 p0 = e->posture.pos_prev, p1 = e->posture.pos;
    // a thrown Bob-omb goes off on the first step that brings it within its search (3, the "search" script's Search_Collision) of a fighter's
    // hurtbox: the blast (its "born" motion's game script: 25 damage, size 16) in that same tick, credited to no one, so its thrower is hit too
    // (item_bombhei_fox 1198: Mario and Fox both 31.785; claim sm4sh.item.bombhei-blast)
    // (walking, the same: item_bombhei_walk 1330, Fox 25 with no speed's share, the bomb 5.6 from his place)
    // (not on the walk's first tick: Fox already in reach as it starts walking, item_bombhei_walk2 1987, goes off on the next, 1988)
    if ((x->status == S4IT_ST_THROW || (walking && x->status_frame > 0.0F)) && d->kind == 62 && d->blast) {
        bool near = false;
        const Vec3 sp = walking ? p0 : p1;   // (walking, its search is where the last tick left it: 53.787 at 1330, not 54.387)
        for (s32 i = 0; i < w->nentities && !near; i++) {
            const Entity *v = &w->entities[i];
            if (v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_SM4SH) continue;
            for (u32 k = 0; k < v->hit.body.nhurt && !near; k++) {
                const Hurtbox *h = &v->hit.hurt[k];
                Vec3 ab = v3_sub(h->wb, h->wa), ap = v3_sub(sp, h->wa);
                f32 l2 = ab.x * ab.x + ab.y * ab.y + ab.z * ab.z, t = l2 > 0.0F ? (ap.x * ab.x + ap.y * ab.y + ap.z * ab.z) / l2 : 0.0F;
                t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
                Vec3 q = v3_sub(sp, v3(h->wa.x + ab.x * t, h->wa.y + ab.y * t, h->wa.z + ab.z * t));
                f32 r = 3.0F + h->radius;
                near = q.x * q.x + q.y * q.y + q.z * q.z <= r * r;
            }
        }
        if (near) {
            x->prev_status = x->status;
            x->status = S4IT_ST_BLAST;
            hitbox_clear_all(&e->hit);
            e->art.credit = -1;
            x->situation = 2;   // (off the floor from the blast: item_bombhei_walk 1330, 1331)
            memset(&e->scripts[0], 0, sizeof e->scripts[0]);   // (its motion stays: the blast is the script, the probe's motion 8 frame 1)
            script_start(&e->scripts[0], d->blast, 1.0F, 0.0F, false);
            script_step(w, e, &e->scripts[0], 1.0F, 0.0F);
            if (!walking) item_box_damage(w, e);   // (25 + 3 x 2.395 - 0.4 = 31.785, its flight's step: item_bombhei_fox 1198)
            return;
        }
    }
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ p1.x, p1.y })) {
        x->removed = 1;
        return;
    }
    if (walking) return;
    if (x->sint[2]) {   // the touch's tick is over: bounce or land
        x->sint[2] = 0;
    }
    f32 fy = 0.0F;
    if (!(p1.y < p0.y) || !sm4sh_weapon_floor_cross(w, (Vec2){ p0.x, p0.y - d->ground_dy + 0.5F }, (Vec2){ p1.x, p1.y - d->ground_dy - 0.02F }, &fy)) return;   // (a step ending at its standing place, 0.01 over the floor, touches it: spawn_probe 2236)
    f32 v = -x->speed[1];
    e->posture.pos.y = fy + d->ground_dy + 0.01F;
    if (x->status == S4IT_ST_THROW) hitbox_clear_all(&e->hit);   // a thrown item lands: no more box, its touch tick still thrown (item_sword_mario_throw 1252)
    // a thrown light item (not a battering one) that comes down at a speed of ITEM_THROW_BOUNCE or more bounces once, on at 0.4 of its x speed and
    // up at 0.2 of its speed (the Smart Bomb smash-thrown: 3.107 -> 1.178 on, 0.6175 up, item_smartbomb_smash 1218; the forward throw's 2.49
    // lands: item_smartbomb_fox 1220; claim sm4sh.item.throw-bounce, Tier 4: the threshold lies between the two)
    if (x->status == S4IT_ST_THROW && !d->heavy && d->family != S4IT_SWING && !x->iint[7]) {
        const f32 sp = sm_sqrtf(x->speed[0] * x->speed[0] + x->speed[1] * x->speed[1]);
        if (sp >= ITEM_THROW_BOUNCE) {
            x->speed[0] *= ITEM_LAND_SLIDE;
            x->speed[1] = 0.2F * sp;
            x->iint[7] = 1;
            return;
        }
    }
    if (v >= d->bounce_min && (!d->heavy || x->status == S4IT_ST_THROW)) {   // (a heavy one lands on its first touch from a fall: item_carrier_fox 1063)
        // (a fast touch stays a tick in the fall; only the first one bounces: item_bat_fox 1072, 1110)
        if (!d->heavy) x->speed[0] = 0.0F;   // (a heavy one rolls on through its bounce: item_carrier_fox 1259)
        x->speed[1] = x->sint[3] ? 0.0F : v * d->bounce_k;
        x->sint[3] = 1;   // (bounced once)
        x->sint[2] = 1;
        return;
    }
    if (d->heavy && x->status == S4IT_ST_THROW) {   // a thrown heavy item lands rolling (state 9, its throw motion from frame 0: item_carrier_fox 1268)
        x->speed[1] = 0.0F;
        x->situation = 0;
        x->prev_status = x->status;
        x->status = S4IT_ST_ROLL;
        x->status_frame = 0.0F;
        x->frame = 0.0F;   // (not its script again: no box, Mario rolled over unhurt 1300)
        e->posture.pos.y = fy + d->wait_dy + 0.01F;
        return;
    }
    // a thrown light item (not a battering one) lands sliding at 0.4 of its x speed (the Smart Bomb's 2.2524 -> 0.901, then 0.03 less a tick:
    // item_smartbomb_fox 1220 .. 1250; claim sm4sh.item.land-slide)
    const f32 slide = x->status == S4IT_ST_THROW && d->family != S4IT_SWING ? ITEM_LAND_SLIDE * x->speed[0] : 0.0F;
    x->speed[0] = slide, x->speed[1] = 0.0F;
    x->situation = 0;
    x->iint[4] = 0;
    e->posture.pos.y = fy + d->wait_dy + 0.01F;
    if (x->status == S4IT_ST_BOMB_FALL) {   // (the Bob-omb stands, still in its appear motion: item_bombhei_fox 1109, state 11)
        x->prev_status = x->status;
        x->status = S4IT_ST_BOMB_STAND;
        x->status_frame = 0.0F;
        return;
    }
    if (d->kind == 62 && x->iint[6]) {   // (a walking Bob-omb that fell off its floor walks on where it lands: claim sm4sh.item.bombhei-edge)
        item_state(w, e, S4IT_ST_WAIT, -1);
        x->status_frame = 1.0F;
        return;
    }
    // (a heavy one keeps its fall motion through its landing tick and lies in its wait motion from the next: item_carrier_fox 1063 / 1064)
    item_state(w, e, S4IT_ST_WAIT, x->iint[5] || (d->heavy && x->motion == d->m_fall) ? -1 : d->m_wait >= 0 ? d->m_wait : d->m_fall);
}

// A capsule opens (claim sm4sh.item.capsule-open; item_capsule_throw 2375, item_capsule_smash 2345, recorded specifications): one tick in the
// probe's state 7 in its "born" motion (its open script) going back off what it hit at -0.119 of its x speed and 1.4545 up, then CAPSULE_LOST
// ticks lost (state 6, its "lost" motion), still after one more step, and gone. What it held is born at its place on the opening's tick: the
// trace's (oracle point item.spawn), else a draw from the spawner's table at its place (Tier 4: the game's own draw is not known).
static void capsule_open(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shItemDef *d = sm4sh_item_def(w, e);
    item_state(w, e, S4IT_ST_BLAST, d->m_born);
    x->speed[0] *= -0.119F;
    x->speed[1] = 1.4545F;
    x->iint[9] = 0;
    e->art.credit = -1;
    const Sm4shItemTable *t = sm4sh_item_table(w);
    ItemSpawnFeed fd;
    if (!t || (w->nentities > 0 && oracle(w, &w->entities[0], "item.spawn", &fd, sizeof fd))) return;   // (fed: the spawner takes it)
    u32 total = 0;
    for (u32 k = 0; k < t->ndefs; k++)
        if (t->def[k].family != S4IT_CAPSULE && !t->def[k].heavy) total += t->def[k].gen_weight > 0 ? (u32)t->def[k].gen_weight : 0u;
    if (!total) return;
    u32 r = rng_gameplay(w, -1, "item_capsule", total);
    for (u32 k = 0; k < t->ndefs; k++) {
        const Sm4shItemDef *cd = &t->def[k];
        const u32 wgt = cd->family != S4IT_CAPSULE && !cd->heavy && cd->gen_weight > 0 ? (u32)cd->gen_weight : 0u;
        if (r < wgt) {
            sm4sh_item_spawn(w, cd->kind, (Vec2){ e->posture.pos.x, e->posture.pos.y });
            return;
        }
        r -= wgt;
    }
}

// Its hit (a thrown one): the box goes, a stop, then it bounces off what it hit as the turnip does (claim sm4sh.peach.turnip-flight)
void sm4sh_item_resolve(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shItemDef *d = sm4sh_item_def(w, e);
    e->art.outcome = 0;
    if (d && d->kind == MECHA_KIND) {
        mecha_resolve(w, e);
        return;
    }
    if (d && d->family == S4IT_SHOT && !x->iint[8]) {   // a shot that hit: its box goes, it is lost on the next tick
        const s32 me = entity_index(w, e);
        for (u32 i = 0; i < w->hitlog.n; i++)
            if (w->hitlog.ev[i].attacker == me && (w->hitlog.ev[i].kind == SM_HEV_HIT || w->hitlog.ev[i].kind == SM_HEV_SHIELD)) x->iint[8] = 1;
        if (x->iint[8]) hitbox_clear_all(&e->hit);
        return;
    }
    if (!d || x->status != S4IT_ST_THROW) return;
    const s32 me = entity_index(w, e);
    bool hit = false;
    for (u32 i = 0; i < w->hitlog.n; i++) hit |= w->hitlog.ev[i].attacker == me && w->hitlog.ev[i].kind == SM_HEV_HIT;
    if (!hit) return;
    hitbox_clear_all(&e->hit);
    if (d->kind == 74) {
        // the Smart Bomb thrown into a fighter does not go off: it flies on as it was, in its motion 0xA808921C from then on, lands and lies in
        // it (item_smartbomb_fox 1197 / 1198 .. 1600, item_smartbomb_smash 1197 / 1198 .. 1600: no blast in either; claim sm4sh.item.smartbomb-hit)
        for (u32 k = 0; k < d->nmotions; k++)
            if (d->motion_hash[k] == SMARTBOMB_HIT_MOTION) item_motion(w, e, (s32)k);
        hitbox_clear_all(&e->hit);
        x->iint[5] = 1;   // (it keeps that motion as it lands)
        // (its x speed at most 3.0025 from then: the smash throw's 3.3205 flies on at 3.0 a tick, the forward one's 2.3099 as it was:
        // item_smartbomb_smash 1198, item_smartbomb_fox 1198; Tier 4, two samples)
        if (sm_absf(x->speed[0]) > SMARTBOMB_HIT_VX) x->speed[0] = x->speed[0] < 0.0F ? -SMARTBOMB_HIT_VX : SMARTBOMB_HIT_VX;
        x->frame = -x->rate;   // (its motion at frame 0 on the next tick: 1198)
        return;
    }
    if (d->family == S4IT_CAPSULE) {   // a capsule opens where it hit (claim sm4sh.item.capsule-open)
        capsule_open(w, e);
        return;
    }
    if (d->family == S4IT_BOMB) {   // a bomb goes off where it hit
        item_state(w, e, S4IT_ST_LOST, -1);
        return;
    }
    if (d->heavy) {   // a heavy one holds through the hit's stop (the hitlag), then flies on its way at a quarter of its speed, 1.9169 up
        s32 lag = 0;   // (the Rolling Crate thrown into Mario: still 1226 .. 1237 for his 13, then -0.7747, 1.9169: item_carrier_fox 1225 .. 1238; one sample)
        for (u32 i = 0; i < w->hitlog.n; i++)
            if (w->hitlog.ev[i].attacker == me && w->hitlog.ev[i].kind == SM_HEV_DAMAGE && w->hitlog.ev[i].hitlag > lag) lag = w->hitlog.ev[i].hitlag;
        x->stop = (u8)(lag > 0 ? lag : 0);
        x->speed[0] = 0.2498F * x->speed[0];   // (0.7747 of 3.1008)
        x->speed[1] = 1.9169F;
        return;
    }
    x->speed[0] = -0.2F * x->speed[0];   // (the sword thrown into Mario: -3.3229 -> 0.6645 back, 2.0792 up from the next tick, no stop;
    x->speed[1] = 0.2F * x->speed[1] + 1.935F;   // item_sword_smash 1197 / 1198: one sample, the y rule a fit)
}

void sm4sh_item_late(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    e->art.life = (f32)x->iint[4];
    if (x->removed) {
        // (its looping sounds end with it, as a weapon's: Mechakoopa's walk loop played on after it went, to the end of the match)
        if (item_sounds(sm4sh_item_def(w, e))) sm4sh_sound_weapon_gone(w, e);
        world_despawn(w, e);
    }
}

bool sm4sh_item_script(World *w, Entity *e, u32 op, u32 opcode, const u32 *a, u32 n)
{
    (void)w, (void)e, (void)op, (void)opcode, (void)a, (void)n;
    return false;   // (its boxes and their changes: the weapon's table)
}

// --- the fighter's side --------------------------------------------------------------------------------------------------------------

s16 sm4sh_item_hand_bone(const World *w, const Entity *f)
{
    if (f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_SM4SH) return -1;
    const Sm4shChar *c = sm4sh_char((World *)w, f);
    return c ? c->joint_std[ITEM_HAND_JOINT] : -1;
}

Entity *sm4sh_item_of(World *w, const Entity *holder)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_item(e) || sm4sh_cwext(e)->removed || sm4sh_cwext(e)->status != S4IT_ST_HAVE) continue;
        if (article_owner(w, e) == holder) return e;
    }
    return NULL;
}

u32 sm4sh_item_traits(const World *w, const Entity *holder)
{
    Entity *e = sm4sh_item_of((World *)w, holder);
    const Sm4shItemDef *d = e ? sm4sh_item_def(w, e) : NULL;
    if (!d) return 0;
    if (d->family == S4IT_SWING) return S4IT_TRAIT_SWING;
    if (d->family == S4IT_SHOOT) return S4IT_TRAIT_SHOOT;   // (ItemModule 5: 8 -> 0, 2 -> 1 with the Ray Gun, item_raygun_fox 1190)
    return S4IT_TRAIT_THROW;
}

// The fighter's pickup box (fighter_param 143 .. 146 on the ground, 147 .. 150 in the air: its centre forward and up, width, height;
// claim sm4sh.item.pickup-box) against the item's (its place +- box)
static Entity *nearest_pickable_k(World *w, const Entity *f, s32 heavy);
static Entity *nearest_pickable(World *w, const Entity *f) { return nearest_pickable_k(w, f, -1); }
// heavy: 0 the light items only, 1 the heavy ones, -1 either
static Entity *nearest_pickable_k(World *w, const Entity *f, s32 heavy)
{
    if (f->kind != SM_KIND_FIGHTER) return NULL;
    const bool air = f->situation != SM_GROUND;
    f32 cx = sm4sh_fp(w, f, air ? 147 : 143), cy = sm4sh_fp(w, f, air ? 148 : 144);
    f32 hw = sm4sh_fp(w, f, air ? 149 : 145) * 0.5F, hh = sm4sh_fp(w, f, air ? 150 : 146);
    f32 lr = (f32)f->posture.facing;
    f32 bx = f->posture.pos.x + cx * lr, by = f->posture.pos.y + cy;
    Entity *best = NULL;
    f32 bd = 1e30F;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_item(e)) continue;
        const Sm4shWeaponExt *x = sm4sh_cwext(e);
        // (a thrown one in flight too: the catch is the same pickup, ItemLightPickup on A as it comes down past the hand; the sword thrown up
        // and caught at 20.15 and 16.15 over Fox, item_catch_sword_a 1314, _b 1316; claim sm4sh.item.catch)
        if (x->removed || (x->status != S4IT_ST_WAIT && x->status != S4IT_ST_FALL && x->status != S4IT_ST_BOMB_STAND && x->status != S4IT_ST_BOMB_FALL
                           && x->status != S4IT_ST_THROW)) continue;
        const Sm4shItemDef *d = sm4sh_item_def(w, e);
        if (!d || d->family == S4IT_SHOT || (heavy >= 0 && d->heavy != (u8)heavy)) continue;   // (a gun's shot is never picked up)
        if (d->kind == MECHA_KIND) continue;   // (Mechakoopa's pickup and throw are not ported: divergence sm4sh.koopajr.articles-open)
        f32 ix = e->posture.pos.x, iy = e->posture.pos.y;
        if (ix + d->box[1] < bx - hw || ix + d->box[0] > bx + hw || iy + d->box[3] < by - hh || iy + d->box[2] > by + hh) continue;
        f32 dx = ix - f->posture.pos.x, dd = dx * dx + (iy - by) * (iy - by);
        if (dd < bd) bd = dd, best = e;
    }
    return best;
}

s32 sm4sh_item_pickable(World *w, const Entity *f)
{
    return !sm4sh_item_of(w, f) && nearest_pickable_k(w, f, 0) ? 1 : 0;
}

s32 sm4sh_item_pickable_heavy(World *w, const Entity *f)
{
    return !sm4sh_item_of(w, f) && nearest_pickable_k(w, f, 1) ? 1 : 0;
}

bool sm4sh_item_pickable_eat(World *w, const Entity *f)
{
    Entity *e = nearest_pickable(w, f);
    const Sm4shItemDef *d = e ? sm4sh_item_def(w, e) : NULL;
    return d && d->family == S4IT_EAT;
}

bool sm4sh_item_pickup(World *w, Entity *f)
{
    if (sm4sh_item_of(w, f)) return false;
    Entity *e = nearest_pickable(w, f);
    if (!e) return false;
    const Sm4shItemDef *d = sm4sh_item_def(w, e);
    article_hand_over(w, e, f);
    item_state(w, e, S4IT_ST_HAVE, d->m_have);
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->speed[0] = x->speed[1] = 0.0F;
    x->situation = 2;
    x->iint[4] = 0;
    x->iint[6] = 0;   // (a walking Bob-omb picked up stops walking)
    if (d->kind == 62) x->rate = 5.0F;   // (the Bob-omb's have motion runs 5 frames a tick in the hand: item_bombhei_fox 1152 .. 1194)
    hold_place(w, e, f);
    x->created = 1;   // (taken in the holder's motion update: its own update of this tick is over, its have motion at frame 0, item_food_fox 1152)
    return true;
}

// ACMD Generate_Item(kind) of a fighter's motion: the match item made straight into its hand (Peach's Vegetable's rare pulls, her SpecialLw's game
// script when her status int 5 holds 62, 68 or 47: the Bob-omb, Mr. Saturn, the Beam Sword; claim sm4sh.peach.turnip-rare). A kind the item table
// does not have (Mr. Saturn, 68) makes nothing. Its first tick in the hand is the pickup's.
bool sm4sh_item_generate(World *w, Entity *f, s32 kind)
{
    if (sm4sh_item_of(w, f)) return false;
    Entity *e = sm4sh_item_spawn(w, kind, (Vec2){ f->posture.pos.x, f->posture.pos.y });
    if (!e) return false;
    const Sm4shItemDef *d = sm4sh_item_def(w, e);
    article_hand_over(w, e, f);
    item_state(w, e, S4IT_ST_HAVE, d->m_have);
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->speed[0] = x->speed[1] = 0.0F;
    x->situation = 2;
    x->lr = (s8)f->posture.facing;
    e->posture.facing = x->lr;
    if (d->kind == 62) x->frame = 0.0F, x->rate = 5.0F;   // (as a picked-up Bob-omb: sm4sh_item_pickup)
    hold_place(w, e, f);
    e->posture.pos_prev = e->posture.pos;
    x->created = 1;
    return true;
}

void sm4sh_item_consume(World *w, Entity *f)
{
    Entity *e = sm4sh_item_of(w, f);
    const Sm4shItemDef *d = e ? sm4sh_item_def(w, e) : NULL;
    if (!d || d->family != S4IT_EAT) return;
    heal(f, d->heal);
    sm4sh_wext(e)->removed = 1;
}

// The light throws' speeds by the thrower's motion, before the thrower's item throw speed multiplier (fighter_param 60: Fox's 0.93) and the
// first step's brake and gravity (claim sm4sh.item.throw-speed): the forward one from the Smart Bomb's (item_smartbomb_fox 1198: 2.3099,
// 0.633 a tick), the smash ones from the Beam Sword's glide toss (item_sword_glide 1200: 3.3229, 0.5709), the grab button's toss from the
// sword's and the bat's (item_sword_fox 1424, item_bat_fox 1406: back 0.3391, up 1.9233 before gravity). The up and down ones keep Peach's
// turnip's (sm4sh_art_peach.c kTurnipThrow, scaled alike; Tier 4). `power` scales the throw box's damage (1 for every
// recorded throw: the speed's share is item_box_damage's).
static const struct { s32 motion; f32 vx, vy, power; } kThrow[] = {
    { 0x115, 2.4864516F, 0.7599720F, 1.0F }, { 0x116, 2.4864516F, 0.7599720F, 1.0F },   // ItemLightThrowF / B (the back throw turns first; y 0.759972: the Smart Bomb's and the Bob-omb's damage to 1e-5)
    { 0x119, 3.5731183F, 0.69457F, 1.0F }, { 0x11A, 3.5731183F, 0.69457F, 1.0F },   // F4 / B4
    { 0x117, 0.0F, 3.1F, 1.0F }, { 0x11B, 0.0F, 4.1F, 1.0F },   // Hi / Hi4 (the light one: 2.883 = 3.1 x 0.93, item_catch_fox_a 1202; the smash: 3.813 = 4.1 x 0.93, item_sword_throws 1201 / 1202)
    { 0x118, 0.0F, -1.5053763F, 1.0F }, { 0x11C, 0.0F, -1.5053763F, 1.0F },   // Lw / Lw4
    { 0x11D, 2.4864516F, 0.7599720F, 1.0F },                                // Dash
    { 0x11E, -0.3647312F, 2.0680645F, 1.0F },                               // ThrowDrop, the grab button's toss: back and up
    { 0x11F, 2.4864516F, 0.7599720F, 1.0F }, { 0x120, 2.4864516F, 0.7599720F, 1.0F },   // the air F / B
    { 0x121, 0.0F, 3.1F, 1.0F }, { 0x122, 0.0F, -1.5053763F, 1.0F },
    { 0x123, 3.5731183F, 0.69457F, 1.0F }, { 0x124, 3.5731183F, 0.69457F, 1.0F }, { 0x125, 0.0F, 4.1F, 1.0F },
    { 0x126, 0.0F, -1.5053763F, 1.0F },
    // the heavy throws (ItemHeavyThrowF .. B4): the forward one from the Rolling Crate's hit (item_carrier_fox 1225: its damage 21.086 = 12 + 3 x
    // 3.162 - 0.4 and its flight after the hit, a quarter of the speed; Tier 4: the split of the speed between x and y, the others the same)
    { 0x12B, 3.3342F, 0.665664F, 1.0F }, { 0x12C, 3.3342F, 0.665664F, 1.0F }, { 0x12D, 0.0F, 3.3342F, 1.0F }, { 0x12E, 0.0F, -1.5053763F, 1.0F },
    { 0x12F, 3.3342F, 0.665664F, 1.0F }, { 0x130, 3.3342F, 0.665664F, 1.0F },
};

bool sm4sh_item_throw(World *w, Entity *f, f32 dx, f32 dy)
{
    Entity *e = sm4sh_item_of(w, f);
    const Sm4shItemDef *d = e ? sm4sh_item_def(w, e) : NULL;
    if (!d) return false;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const s32 mo = sm4sh_cext(f)->motion;
    f32 vx = kThrow[0].vx, vy = kThrow[0].vy, pw = 1.0F;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kThrow); i++)
        if (kThrow[i].motion == mo) vx = kThrow[i].vx, vy = kThrow[i].vy, pw = kThrow[i].power;
    const f32 mul = d->throw_mul * sm4sh_fp(w, f, 60);
    x->lr = (s8)f->posture.facing;
    e->posture.facing = x->lr;
    x->sint[1] = 0;
    x->sint[3] = d->heavy ? 0 : 1;   // (a thrown item does not bounce; a heavy one does, once: item_carrier_fox 1259)
    x->speed[0] = vx * mul * (f32)x->lr, x->speed[1] = vy * mul;
    item_state(w, e, S4IT_ST_THROW, d->m_throw);
    for (u32 i = 0; i < SM_HITBOXES; i++) {   // its throw motion's box: the script's damage x the throw's power x the thrower's item damage
        Hitbox *hb = &e->hit.hb[i];               // multiplier (fighter_param 61)
        if (hb->state == SM_HB_OFF) continue;
        hb->damage *= pw * sm4sh_fp(w, f, 61);
        x->ifloat[i] = hb->damage;   // (its script's damage: the speed's share is added each step, item_box_damage)
        hitbox_clear_records(hb);
    }
    // (on the throw's own tick the box reads the first step's speed, after its brake and gravity: 3.3851 for the sword, item_sword_smash 1197)
    item_box_damage_v(e, x->speed[0], x->speed[1]);
    // its place on the throw's tick: the thrower's plus the offset times the thrower's size (Fox's 11, 5.5 at 1.08: 11.88 ahead, 5.94 up,
    // item_smartbomb_fox 1197), out of the floor the thrower stands on (the sword at its lying height 8.035, item_sword_smash 1197); it flies
    // from the next tick
    const f32 sz = sm4sh_fp(w, f, SM4SH_FP_SIZE) > 0.0F ? sm4sh_fp(w, f, SM4SH_FP_SIZE) : 1.0F;
    f32 py = f->posture.pos.y + dy * sz;
    if (f->situation == SM_GROUND && py < f->posture.pos.y + d->wait_dy) py = f->posture.pos.y + d->wait_dy;
    e->posture.pos = e->posture.pos_prev = v3(f->posture.pos.x + dx * sz * (f32)x->lr, py, 0.0F);
    x->created = 1;   // (made in the thrower's motion update: no step of its own this tick)
    return true;
}

// ITEM_ACTION(n) of a swing's script (its frame 2: SwordSwing1, BatSwing1): the held item's motion starts again (item_sword_fox 1182: frame 0)
void sm4sh_item_action(World *w, Entity *f, s32 action)
{
    (void)action;
    Entity *e = sm4sh_item_of(w, f);
    const Sm4shItemDef *d = e ? sm4sh_item_def(w, e) : NULL;
    if (!d) return;
    item_motion(w, e, d->m_have);
    sm4sh_wext(e)->created = 1;   // (in the holder's motion update: its own update of this tick is over)
}


// The item command word (ControlModule 0xE 0xA (2)) an item button makes: an attack's as for Link's bomb (sm4sh_artl_item_cmd); the grab button's
// the smash throw the stick's flick gives (forward 0x100401, back 0x100402, up 0x100404, down 0x100408: item_sword_smash 1190), else the
// toss 0x1602C0 (its 0x40: ItemLightThrowDrop, item_sword_fox 1400); claim sm4sh.item.commands
u32 sm4sh_item_cmd(const World *w, const Entity *f)
{
    const Sm4shExt *x = sm4sh_cext(f);
    if (!(x->pad.cmd & S4_CMD_CATCH)) return sm4sh_artl_item_cmd(f);
    const f32 sx = x->pad.stick[0] * (f32)f->posture.facing, sy = x->pad.stick[1];
    if (sm_absf(sx) >= sm4sh_cp(w, f, SM4SH_CP_DASH_STICK_X) && (f32)x->pad.flick[0] < sm4sh_cp(w, f, SM4SH_CP_DASH_FLICK_X))
        return sx > 0.0F ? 0x100401u : 0x100402u;
    if (sy >= sm4sh_cp(w, f, 58) && (f32)x->pad.flick[1] < sm4sh_cp(w, f, 59)) return 0x100404u;
    if (sy <= sm4sh_cp(w, f, 60) && (f32)x->pad.flick[1] < sm4sh_cp(w, f, 61)) return 0x100408u;
    return 0x1602C0u;
}

static void part_set(World *w, Entity *f, s32 kind, f32 frame);

// ItemModule (sys 0x3E; the selectors the common statuses read: msc script_43, script_1173, script_1180; claim sm4sh.item.natives):
// 0 / 1 the light / heavy items in the pickup box, 2 (trait) the trait of the one the pickup takes (0x2000: food, eaten), 4 the items in
// the hand, 5 (trait) the held one's trait (S4IT_TRAIT_*), 0x11 its kind (-1 none), 0x22 whether the hand may take one
// The statuses that play a partial motion on the upper body (MotionModule part 1): ItemShoot's (a gun's fire) and Villager's watering, Timber's
// second press (0x168 .. 0x172: legs ShootLegsWait 0x163, the can's SpecialLw2 0x2AD on top, its end 54 ending the status; sp_murabito_lw_full
// 470 `12: 17 1 2ad 0 0 3f800000`, 524 `12: 1a 1 -> 1`; claim sm4sh.murabito.water-partial)
static bool rockman_part(const World *w, const Entity *f, u32 layer);

static bool part_scope(const World *w, const Entity *f)
{
    s32 st = sm4sh_cext(f)->status;
    if (st >= S4ST_ITEM_SHOOT && st <= S4ST_ITEM_SHOOT_LAST) return true;
    if (rockman_part(w, f, 4)) return true;
    return st >= 0x168 && st <= 0x172 && sm4sh_msc_s4v_fighter(w, f);
}

// ItemShoot's MotionModule partial layer (0x17 set, 0x15 its kind, 0x1A its end, 0x19 off: item_raygun_fox 1190 `12: 17 1 170 0 3f800000`,
// 1214 `12: 1a 1 -> 1`, `12: 15 1 -> 170`); scoped to the statuses that play one (part_scope)
// Mega Man's buster on his upper body: layer 4 in his normals' statuses 0x159 .. 0x160 (script_2307: AttackS3Start / AttackS3 / AttackS3End
// 0x248 .. 0x24A over the walking fire 0x15A's walk; sp_rockman_jab_walk 386 `12: 17 4 249 0 3f800000 3f800000 1`, 397 `12: 1a 4 -> 1`, 413
// the End's end and the walk). Unbound, 0x15 read "none" and 0x1A the walk motion's end, which never comes: 0x15A walked on in place
// (the 2026-12-20 playtest's "after the jab he can't walk"; claim sm4sh.rockman.buster-partial)
static bool rockman_part(const World *w, const Entity *f, u32 layer)
{
    if (layer != 4 || f->kind != SM_KIND_FIGHTER) return false;
    const Sm4shChar *ch = sm4sh_char(w, f);
    if (!ch || strcmp(ch->base.name, "rockman") || ch->msc_first <= 0) return false;
    const s32 st = sm4sh_cext(f)->status;
    return st >= ch->msc_first + 7 && st <= ch->msc_first + 14;
}

bool sm4sh_part_sys(World *w, Entity *f, u32 id, const u32 *a, u32 n, u32 *ret)
{
    if (id == 0x13 && n >= 2 && a[0] == 0xD && rockman_part(w, f, a[1])) {   // (the layer's frame: script_2307 sets the next part at it)
        const f32 r = sm4sh_cext(f)->part_frame;
        memcpy(ret, &r, sizeof r);
        return true;
    }
    if (id == 0x12 && n >= 2 && a[0] == 0x18 && rockman_part(w, f, a[1])) { *ret = 0; return true; }   // (before a new part: no effect seen)
    if (id == 0x12 && n >= 2 && f->kind == SM_KIND_FIGHTER && ((a[1] == 1 && part_scope(w, f)) || rockman_part(w, f, a[1]))) {
        Sm4shExt *x = sm4sh_ext(f);
        switch (a[0]) {
        case 0x17:
            if (n >= 4) {   // (layer, kind, 0, frame, rate[, flag]): the frame is the fifth word (Mega Man's AttackS3 from 1, sp_rockman_jab_walk 386)
                f32 fr;
                memcpy(&fr, &a[n >= 5 ? 4 : 3], sizeof fr);
                // (Mega Man's buster part plays its pose only: its AttackS3 script's GENERATE_ARTICLE_ENABLE made a second pellet beside the
                // one the game makes at 386, sp_rockman_jab_walk)
                if (a[1] == 4) {
                    memset(&f->scripts[SM4SH_PART_THREAD], 0, sizeof f->scripts[SM4SH_PART_THREAD]);
                    x->part_kind = (s16)(a[2] + 1);
                    x->part_frame = fr;
                } else part_set(w, f, (s32)a[2], fr);
            }
            *ret = 0;
            return true;
        case 0x15:
            *ret = x->part_kind ? (u32)(x->part_kind - 1) : 0xFFFFFFFFu;
            return true;
        case 0x1A: {
            const Sm4shMotionDef *m = x->part_kind ? sm4sh_motion_def(w, f, x->part_kind - 1) : NULL;
            *ret = !x->part_kind || (m && x->part_frame >= m->end) ? 1u : 0u;
            return true;
        }
        case 0x19:
            x->part_kind = 0;
            memset(&f->scripts[SM4SH_PART_THREAD], 0, sizeof f->scripts[SM4SH_PART_THREAD]);
            *ret = 0;
            return true;
        default:
            break;
        }
    }
    return false;
}

bool sm4sh_item_sys(World *w, Entity *f, u32 id, const u32 *a, u32 n, u32 *ret)
{
    if (!n || f->kind != SM_KIND_FIGHTER || !sm4sh_item_table(w)) return false;
    Entity *held = sm4sh_item_of(w, f);
    const Sm4shItemDef *hd = held ? sm4sh_item_def(w, held) : NULL;
    // ControlModule 0xE 0xA (2): the item commands, which pick the item throw's direction (common script_1180), as with Link's bomb
    if (id == 0x0E && hd && n >= 2 && a[0] == 0xA && a[1] == 2) {
        *ret = sm4sh_cmd_cat(sm4sh_cext(f), 2) | sm4sh_item_cmd(w, f);
        return true;
    }
    // sys 0x40 1 (the item's group, the swing): the swing motion's rate (msc script_1728: the group by kind, the attack by status)
    if (id == 0x40 && hd && a[0] == 1) {
        f32 r = 1.0F;
        memcpy(ret, &r, sizeof r);
        return true;
    }
    // sys 0x40 0 in the item statuses (0x8A .. 0x97): the motion rate's scale, 1 (ItemHeavyPickup's motion at 1 x common 0xA6 = 2:
    // item_carrier_fox 1150 `40: 0 -> 3f800000`, `12: 1 127 0 40000000`); scoped to those statuses as the swings' MotionModule 0x26
    if (id == 0x40 && a[0] == 0 && sm4sh_cext(f)->status >= S4ST_ITEM_LIGHT_PICKUP && sm4sh_cext(f)->status <= S4ST_ITEM_SWING_DASH) {
        f32 r = 1.0F;
        memcpy(ret, &r, sizeof r);
        return true;
    }
    if (sm4sh_part_sys(w, f, id, a, n, ret)) return true;
    // (the partial motion's frame and rate, MotionModule 0x13 0xD / 0xE part 1: the dash's fire hands them over to 0x98 as it ends, which
    // sets the partial again at that frame, item_raygun_miss 1346 `13: d 1 -> 41c00000`; GroundModule 0x1B 0 answers 1.0 on the flat floor
    // there, and the dash goes back to 0x98, not to its brake 0x9A: Tier 4, one sample, read as the floor normal's y)
    if (sm4sh_cext(f)->status >= S4ST_ITEM_SHOOT && sm4sh_cext(f)->status <= S4ST_ITEM_SHOOT_LAST) {
        const Sm4shExt *x = sm4sh_cext(f);
        f32 r;
        if (id == 0x13 && n >= 2 && a[1] == 1 && (a[0] == 0xD || a[0] == 0xE)) {
            r = a[0] == 0xD ? x->part_frame : 1.0F;
            memcpy(ret, &r, sizeof r);
            return true;
        }
        if (id == 0x1B && a[0] == 0 && f->situation == SM_GROUND) {
            r = 1.0F;
            memcpy(ret, &r, sizeof r);
            return true;
        }
    }
    if (id != 0x3E) return false;
    switch (a[0]) {
    case 0:
        if (!held && !nearest_pickable(w, f)) return false;
        *ret = (u32)sm4sh_item_pickable(w, f);
        return true;
    case 1:
        if (!held && !nearest_pickable(w, f)) return false;
        *ret = !held && nearest_pickable_k(w, f, 1) ? 1u : 0u;
        return true;
    case 2:
        if (!nearest_pickable(w, f)) return false;
        *ret = n >= 2 && a[1] == 0x2000 ? (u32)sm4sh_item_pickable_eat(w, f) : 0u;
        return true;
    case 4:
        if (!hd) return false;
        *ret = 1;
        return true;
    case 5:
        if (!hd) return false;
        *ret = n >= 2 ? (sm4sh_item_traits(w, f) & a[1]) != 0 : 0u;
        return true;
    case 0x11:
        if (!hd) return false;
        *ret = (u32)hd->kind;
        return true;
    case 0x22:
        if (held || !nearest_pickable(w, f)) return false;
        *ret = 1;
        return true;
    case 0x13: case 0x1C:   // (1 with the bat in hand: 0x13 (0x65) as the swing ends, 0x1C (0, 0) in the smash swing's start, item_bat_fox 1213, 1240)
        if (!hd) return false;
        *ret = 1;
        return true;
    case 0x1A:   // a gun's shots left (16, 15, 14: item_raygun_fox 1190, 1230, 1270)
        if (!hd || hd->family != S4IT_SHOOT) return false;
        *ret = (u32)sm4sh_cwext(held)->iint[8];
        return true;
    case 0x1B:   // (1 with the gun in hand as ItemShoot ends: item_raygun_fox 1214)
        if (!hd || hd->family != S4IT_SHOOT) return false;
        *ret = 1;
        return true;
    case 0x19:   // (-1 with the bat in hand: item_bat_fox 1157)
        if (!hd) return false;
        *ret = (u32)-1;
        return true;
    default:
        return false;
    }
}

// --- a gun's fire (ItemShoot 0x98; claims sm4sh.item.shoot, sm4sh.item.shoot-partial) ---

// The partial motion's tick: its frame on by 1 and its game script stepped to it (the fire at ItemShoot's frame 9: item_raygun_fox 1199, set
// at 1190); outside ItemShoot it goes (the status's exit takes it off: MotionModule 0x19, 1214)
void sm4sh_item_part_step(World *w, Entity *f)
{
    Sm4shExt *x = sm4sh_ext(f);
    if (!x->part_kind) return;
    if (!part_scope(w, f)) {   // (it runs on from 0x98 into the dash's 0x9D: item_raygun_miss 1320 .. 1329)
        x->part_kind = 0;
        memset(&f->scripts[SM4SH_PART_THREAD], 0, sizeof f->scripts[SM4SH_PART_THREAD]);
        return;
    }
    x->part_frame += 1.0F;
    script_step(w, f, &f->scripts[SM4SH_PART_THREAD], 1.0F, x->part_frame);
}

static void part_set(World *w, Entity *f, s32 kind, f32 frame)
{
    Sm4shExt *x = sm4sh_ext(f);
    memset(&f->scripts[SM4SH_PART_THREAD], 0, sizeof f->scripts[SM4SH_PART_THREAD]);
    x->part_kind = (s16)(kind + 1);
    x->part_frame = frame;
    const Sm4shMotionDef *m = sm4sh_motion_def(w, f, kind);
    if (m && m->game) {
        script_start(&f->scripts[SM4SH_PART_THREAD], m->game, 1.0F, frame, false);
        script_step(w, f, &f->scripts[SM4SH_PART_THREAD], 1.0F, frame);
    }
}

void sm4sh_item_fire(World *w, Entity *f)
{
    Entity *g = sm4sh_item_of(w, f);
    const Sm4shItemDef *d = g ? sm4sh_item_def(w, g) : NULL;
    if (!d || d->family != S4IT_SHOOT) return;
    Sm4shWeaponExt *gx = sm4sh_wext(g);
    if (gx->iint[8] <= 0) return;   // (empty: no shot; not recorded)
    gx->iint[8]--;
    for (u32 k = 0; k < d->nmotions; k++)   // the gun's fire motion from frame 0 (motion 0 at 1199)
        if (d->motion_hash[k] == RAYGUN_FIRE_MOTION) item_motion(w, g, (s32)k);
    gx->created = 1;   // (in the holder's motion update: its own update of this tick is over)
    const f32 sz = sm4sh_fp(w, f, SM4SH_FP_SIZE) > 0.0F ? sm4sh_fp(w, f, SM4SH_FP_SIZE) : 1.0F;
    const f32 lr = (f32)f->posture.facing;
    Entity *s = sm4sh_item_spawn(w, d->kind + 1, (Vec2){ f->posture.pos.x + RAYGUN_SHOT_X * sz * lr, f->posture.pos.y + RAYGUN_SHOT_Y * sz });
    const Sm4shItemDef *sd = s ? sm4sh_item_def(w, s) : NULL;
    if (!sd) return;
    Sm4shWeaponExt *sx = sm4sh_wext(s);
    article_hand_over(w, s, f);   // (credited to the shooter; the probe's owner -1)
    sx->lr = (s8)f->posture.facing;
    s->posture.facing = sx->lr;
    sx->speed[0] = RAYGUN_SHOT_SPEED * lr, sx->speed[1] = 0.0F;
    sx->sfloat[0] = RAYGUN_SHOT_X * sz * lr, sx->sfloat[1] = RAYGUN_SHOT_Y * sz;
    sx->sint[1] = 1;
    // born in its flight motion ("throw", motion 2 at 1199), its box out on that tick: it hit Mario 5.2 off on its first tick
    sx->status = S4IT_ST_BORN;
    item_motion(w, s, sd->m_throw);
    script_step(w, s, &s->scripts[0], 1.0F, 0.0F);
}

// The Z-drop (claim sm4sh.item.zdrop): the item leaves the hand where it is held, in the thrown state with no speed, facing the holder's way; it
// falls by its gravity from the next tick (item_sword_zdrop 1200: state 5, motion throw, (0, -0.075, -0.15 ..)); the holder's status goes on
void sm4sh_item_zdrop(World *w, Entity *f)
{
    Entity *e = sm4sh_item_of(w, f);
    const Sm4shItemDef *d = e ? sm4sh_item_def(w, e) : NULL;
    if (!d) return;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->lr = (s8)f->posture.facing;
    e->posture.facing = x->lr;
    x->speed[0] = x->speed[1] = 0.0F;
    x->sint[1] = 0;
    x->sint[3] = 1;
    item_state(w, e, S4IT_ST_THROW, d->m_throw);
    for (u32 i = 0; i < SM_HITBOXES && i < 8; i++) x->ifloat[i] = e->hit.hb[i].state != SM_HB_OFF ? e->hit.hb[i].damage : 0.0F;
    x->created = 1;
}
