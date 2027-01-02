// ult_vfx_models.c — see ult_vfx_models.h. Presentation only.
#include "ult_vfx_models.h"
#include "sm_envonce.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_script.h"
#include "sm_world.h"
#include "ult_acmd.h"
#include "ult_article.h"
#include "ult_status.h"
#include "ult_ft_duckhunt_art_gunman.h"
#include "ult_article_tier1.h"
#include "ult_ft_jack_art_fire.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_lua.h"
#include "ult_script_scan.h"
#include "ult_work.h"

// Weapon kind -> the article folder of its model. Tier 4: the archive's fighter/<owner>/model folders (bowarrow, boomerang, needle, drcapsule,
// missile) against the trace's weapon kind names (link_bowarrow, pit_bowarrow, ...). Not listed: weapons that are effects in the game (the
// blasters' bullets, the fireballs, the charge shot, the thunder jolts' skeleton), items, and the weapons drawn by the template path
// (ult_draw_articles' kUltShotArticle).
static const struct { s32 kind; const char *owner, *art; } kModels[] = {
    { ULT_WK_LINK_BOWARROW, "link", "bowarrow" },     { ULT_WK_TOONLINK_BOWARROW, "toonlink", "bowarrow" }, { ULT_WK_YOUNGLINK_BOWARROW, "younglink", "bowarrow" },
    { ULT_WK_PIT_BOWARROW, "pit", "bowarrow" },       { ULT_WK_PITB_BOWARROW, "pitb", "bowarrow" },
    { ULT_WK_LINK_BOOMERANG, "link", "boomerang" },   { ULT_WK_TOONLINK_BOOMERANG, "toonlink", "boomerang" }, { ULT_WK_YOUNGLINK_BOOMERANG, "younglink", "boomerang" },
    { ULT_WK_SHEIK_NEEDLE, "sheik", "needle" },
    { ULT_WK_MARIOD_DRCAPSULE, "mariod", "drcapsule" },
    { ULT_WK_MURABITO_CLAYROCKET, "murabito", "clayrocket" }, { ULT_WK_SHIZUE_CLAYROCKET, "shizue", "clayrocket" },
    { ULT_WK_SAMUS_MISSILE, "samus", "missile" },     { ULT_WK_SAMUS_SUPERMISSILE, "samus", "missile" },
    // round 31d: the other weapons whose folder exists (item 4 of the round: archive folders named like the weapon kind, tier 4; a folder that names no mesh draws nothing).
    // Not compared with the game's frames except where the round's report says so.
    { ULT_WK_DEDEDE_GORDO, "dedede", "gordo" },       { ULT_WK_DUCKHUNT_CLAY, "duckhunt", "clay" },    { ULT_WK_DUCKHUNT_CAN, "duckhunt", "can" },
    { ULT_WK_MURABITO_SEED, "murabito", "seed" },     { ULT_WK_MURABITO_SPROUT, "murabito", "sprout" }, { ULT_WK_MURABITO_TREE, "murabito", "tree" },
    { ULT_WK_MURABITO_STUMP, "murabito", "stump" },   { ULT_WK_MURABITO_HOUSE, "murabito", "house" },   { ULT_WK_MURABITO_BALLOON, "murabito", "balloon" },
    { ULT_WK_PACMAN_TRAMPOLINE, "pacman", "trampoline" }, { ULT_WK_PACKUN_SPIKEBALL, "packun", "spikeball" },
    { ULT_WK_PEACH_KINOPIO, "peach", "kinopio" },     { ULT_WK_DAISY_KINOPIO, "daisy", "kinopio" },
    { ULT_WK_KOOPAJR_CANNONBALL, "koopajr", "cannonball" }, { ULT_WK_MARIO_PUMP, "mario", "pump" },
    { ULT_WK_ROCKMAN_RUSHCOIL, "rockman", "rushcoil" },
    // PB-NOTES-E: the bombs are items, their models the archive's item/<kind>/model/body (claim ult.link.bomb-model; "item:" names an item's folder)
    { ULT_WK_LINK_BOMB, "link", "item:linkbomb" },    { ULT_WK_TOONLINK_BOMB, "toonlink", "item:toonlinkbomb" }, { ULT_WK_YOUNGLINK_BOMB, "younglink", "item:younglinkbomb" },
    // PB-U-GLOW (claim ult.model.held-items): the other items a special makes, never drawn (the agent rule's fighter/<owner>/model/<article> has no such
    // folder, or names another weapon of the same kind number): the holy water (Richter's has no folder: Simon's bottle), the Burst Grenade, Snake's grenade
    { ULT_WK_SIMON_HOLYWATER, "simon", "item:simonholywater" }, { ULT_WK_RICHTER_HOLYWATER, "richter", "item:simonholywater" },
    { ULT_WK_SHEIK_BURSTGRENADE, "sheik", "item:explosionbomb" }, { ULT_WK_SNAKE_GRENADE_ITEM, "snake", "item:snakegrenade" },
    // PB-NOTES2-B: Yoshi's egg (thrown, and the one Egg Lay's victim sits in; claim ult.yoshi.egg-model): drawn from fighter/yoshi/model/tamago whoever made it (ult_draw_articles)
    { ULT_WK_YOSHI_TAMAGO, "yoshi", "tamago" },
    // PB-E-SHZ: Zelda's Phantom (fighter/zelda/model/phantom, its own motions build / attack_* / disappear; the owner's note "down B guard has no mesh": the knight
    // was never drawn; claim ult.zelda.phantom-model)
    { ULT_WK_ZELDA_PHANTOM, "zelda", "phantom" },
    // PB-U-PRESENT: the Morph Ball bombs (WEAPON_KIND_SAMUS_BOMB / SAMUSD_BOMB, claim ult.samus.bomb-model): fighter/<owner>/model/bomb, a sphere 4.2 across
    { ULT_WK_SAMUS_BOMB, "samus", "bomb" },           { ULT_WK_SAMUSD_BOMB, "samusd", "bomb" },
    // PB-E3-JK: Arsene (WEAPON_KIND_JACK_DOYLE 0x1EC, fighter/jack/model/doyle): the sim keeps his place, status and clip (claim ult.jack.doyle-follow:
    // the fighter's motion name in FOLLOW, his own stance clips in the specials) but no row drew him, so he was never seen (claim ult.jack.doyle-model)
    { 0x1EC, "jack", "doyle" },
    // PB-E4-PM: Pyra's and Mythra's Aegis (WEAPON_KIND_EFLAME_ESWORD 0x24C, ELIGHT_ESWORD 0x251; fighter/<owner>/model/esword): the sim keeps the held
    // sword at the hand from the first record and Pyra's thrown one in flight (claims ult.eflame.esword-*), but no row drew either: both fighters swung
    // an empty hand in every frame (claim ult.eflame.esword-model). Photon Edge's clones hold one of Mythra's.
    { ULT_WK_EFLAME_ESWORD, "eflame", "esword" },     { ULT_WK_ELIGHT_ESWORD, "elight", "esword" },
    // PB-U-MODELS (claim ult.model.item-weapons; tools/ult/ultmodelcensus.py): weapons the sim makes that the game draws as ITEMS (the lua agent is <owner>_<item>, its
    // model the archive's item/<owner><item>/model/body, which the agent rule's fighter/<owner>/model/<article> does not name: 7 kinds spawned in the scenarios, none drawn)
    { ULT_WK_PEACH_DAIKON, "peach", "item:peachdaikon" }, { ULT_WK_DAISY_DAIKON, "daisy", "item:daisydaikon" },
    { ULT_WK_WARIO_BIKE_ITEM, "wario", "item:wariobike" },   // (the abandoned bike; the ridden one is wario_wariobike, drawn by the agent rule)
    { ULT_WK_PACMAN_KEY, "pacman", "item:pacmankey" },    { ULT_WK_ROCKMAN_METALBLADE, "rockman", "item:metalblade" },
    // PT1219: Pac-Man's other Bonus Fruit items, held over his head through the charge and thrown (ult_ft_pacman_art_fruit.inc, claim ult.pacman.fruit-hold)
    { ULT_WK_PACMAN_CHERRY, "pacman", "item:pacmancherry" }, { ULT_WK_PACMAN_STRAWBERRY, "pacman", "item:pacmanstrawberry" },
    { ULT_WK_PACMAN_ORANGE, "pacman", "item:pacmanorange" }, { ULT_WK_PACMAN_APPLE, "pacman", "item:pacmanapple" },
    { ULT_WK_PACMAN_MELON, "pacman", "item:pacmanmelon" },   { ULT_WK_PACMAN_BOSS, "pacman", "item:pacmanboss" },
    { ULT_WK_PACMAN_BELL, "pacman", "item:pacmanbell" },
    { ULT_WK_WIIFIT_BALL, "wiifit", "item:wiifitball" },  { ULT_WK_BUDDY_BOMB, "buddy", "item:buddybomb" },
    // (Diddy's peanut: the agent is diddy_peanuts_item, the model the fighter's own fighter/diddy/model/peanuts that the template shot path draws too)
    { ULT_WK_DIDDY_PEANUT, "diddy", "peanuts" },
    // PB-U-DIDDY: Diddy's Banana Peel is the common banana item (item/banana/model/body)
    { ULT_WK_DIDDY_BANANA, "diddy", "item:banana" },
    // R7-U-MECHAKOOPA: Bowser Jr.'s Mechakoopa is the item item/mechakoopa (model/body, its motions under motion/body: ult_ft_koopajr_art_mechakoopa.inc)
    { ULT_WK_KOOPAJR_MECHAKOOPA, "koopajr", "item:mechakoopa" },
};

const char *ult_wmodel_model(const char *owner, s32 kind)
{
    (void)owner;
    for (u32 i = 0; i < sizeof kModels / sizeof *kModels; i++)
        if (kModels[i].kind == kind) return kModels[i].art;
    return NULL;
}

// The folder's owner of a kModels row (the weapon kind's fighter: "link" for any Link arrow), NULL when the kind has no row. A copying Kirby's arrows,
// needles, capsules and Toads are the donor's weapons, drawn from the donor's folder (PB-U-KIRBY, claim ult.kirby.copy-weapon-scripts).
const char *ult_wmodel_model_owner(s32 kind)
{
    for (u32 i = 0; i < sizeof kModels / sizeof *kModels; i++)
        if (kModels[i].kind == kind) return kModels[i].owner;
    return NULL;
}

// PB-U-ARTDRAW (claim ult.model.agent-folder): a weapon the sim makes is drawn from the model folder its lua agent names (<owner>_<article> ->
// fighter/<owner>/model/<article>), at its place, playing its motion, unless it is listed here. 68 weapon kinds had a folder with meshes and no
// draw path (tools/ult/ultartmodels.py); one game frame each (headless slot runs) sorted them into these rows and the drawn rest.
// Not drawn by the agent rule:
static const struct { s32 kind; const char *why; } kNotAgentModel[] = {
    // (WEAPON_KIND_DUCKHUNT_GUNMAN 286: drawn since PB-U-GLOW, one of its five figures: ult_wmodel_vis_prefix)
    // (F.L.U.D.D.'s water is drawn by the effect path, MARIO_PUMP_BULLET's strips: claim ult.vfx.fludd-water; its pumpwater model would double it)
    { ULT_WK_MARIO_PUMP_WATER, "drawn by the effect path (claim ult.vfx.fludd-water)" },
};

// The weapons whose model stands on its axis while the game flies it along its facing (the turn is the status code's, PostureModule, not a motion:
// the Crash Bomber's motions have no clip): the model's +y is laid along the facing (sp_rockman_art 515: the drill points at Fox; drawn upright, a dome).
static const s32 kUpForward[] = { ULT_WK_ROCKMAN_CRASHBOMB };

// PT1219 (claim ult.rockman.leafshield-draw): the Leaf Shield's model is laid out in the world's own axes, not the fighters' (+z forward): the sim's leaves
// are its nodes' x and y added to the article's place (ult_ft_rockman_art_leafshield.inc lf_node, equal to the game's boxes), and the left-facing side plays its own
// "reverse" motions rather than a mirror. Drawn with the fighters' turn, the ring stood in the depth plane (the playtest of 2026-12-19: "turned 90 degrees");
// the game's frames (sp_rockman_lw_hold 365) show the four big leaves circling him in the screen's plane. The scale is the leaves' 1.1 from the
// shield's second record (claim ult.rockman.leafshield-model). 0: the usual turn.
f32 ult_wmodel_world_axes(const Entity *e)
{
    if (e->art.kind != ULT_WK_ROCKMAN_LEAFSHIELD || SM_ENV_ONCE("SM_ULT_NOWORLDAXES")) return 0.0F;
    return 1.1F;
}

// The Lloid Rocket (Villager's and Isabelle's): its model stands nose up (+y), its face (+z) along the facing as a fighter's; the game's frames lay it nose first along
// its flight with its face to the camera and an arm on top (sp_murabito_art 505 .. 540; it stood upright in ours: the playtest of 2026-12-19, villager-fox 1; laid by a
// turn about its x or in the screen's plane it showed its side or its top; claim ult.murabito.rocket-turn). Under the turn its code gives it (Posture rot z).
bool ult_wmodel_lay_front(s32 kind)
{
    // (Isabelle's Lloid Trap is not laid: its READY stands in the floor and its FLY goes straight up, lua2cpp_shizue shizue_clayrocket READY main.loop / FLY: its turn is the
    // floor's normal, upright on a flat floor; ult_wmodel_lloid_trap)
    return kind == ULT_WK_MURABITO_CLAYROCKET && !SM_ENV_ONCE("SM_ULT_LLOID_UPRIGHT");
}

// Isabelle's Lloid Trap as the game shows it (claim ult.shizue.lloid-draw): READY (lua2cpp_shizue shizue_clayrocket READY main: VisibilityModule body_off; fix_pos_slow:
// the Have joint param_clayrocket burry_y down) shows only the head (mesh clayrocket_top) sunk into the floor; FLY shows it whole (body_on). True for her trap: *top_only
// and *sink (units down) for this status. Before (the playtest of 2026-12-21, isabelle-fox 4) it lay on its side nose first, as Villager's flight.
bool ult_wmodel_lloid_trap(const World *w, const Entity *e, bool *top_only, f32 *sink)
{
    if (e->art.kind != ULT_WK_SHIZUE_CLAYROCKET) return false;
    const bool ready = ult_cart(e)->status == ULT_WS_ROCKET_READY;
    *top_only = ready;
    *sink = ready ? ult_vl(w, e, "param_clayrocket", "burry_y") : 0.0F;
    return true;
}

bool ult_wmodel_up_forward(s32 kind)
{
    for (u32 i = 0; i < sizeof kUpForward / sizeof *kUpForward; i++)
        if (kUpForward[i] == kind) return true;
    return false;
}

// Weapons riding a joint of their owner (LinkModule): the sim puts each at a fixed point of the joint's frame (ult_ft_snake_art.inc sc_hand, claims
// ult.snake.c4-hand / cypher-hand / nikita-launcher), and that point is where the model's own link joint puts its root: the Nikita's Have rests at
// (0, -0.33, -0.46), the sim's offset (0, 0.3307, 0.4623); the Cypher's HaveRb 4.78 from its rotor, the sim's 4.7779. So the model is drawn as a worn
// one, its link joint on the owner's (claim ult.model.link-turn: the game's sp_snake_art 495 holds the launcher upright along the forearm; at the
// article's place with the facing's turn it lay flat across the chest), playing its own motion.
// The link joint's rest turn counts: the Cypher's HaveRb (on the hand's own turn it stood on edge; the game's 772 holds it level over his head); the
// Nikita's Have has none. Drawn from our mirrored camera the launcher is behind his body: the game's view has the right hand toward the camera.
static const struct { s32 kind; s32 status; const char *joint, *attach; } kLinked[] = {
    { ULT_WK_SNAKE_NIKITA, -1, "haver", "have" },
    { ULT_WK_SNAKE_CYPHER, ULT_WS_CYP_ATTACH, "haver", "haverb" },
    { ULT_WK_SNAKE_C4, ULT_WS_C4_START, "haver", "have" },
    { ULT_WK_DIDDY_GUN, -1, "havel", "have" },
    { ULT_WK_MARIOD_DRCAPSULE, ULT_WS_CAP_HAVED, "havel", "have" },   // (the side taunt's capsule: the sim puts it on HaveL exactly, claim ult.mariod.taunt-capsule)
    { ULT_WK_SHEIK_NEEDLEHAVE, -1, "havel", "have" },
    // PB-W-UFX-MODELS2 (claim ult.shizue.rod-model): Isabelle's Fishing Rod, its Have on her HaveL (the sim's place is that joint's, ult.shizue.rod-place). At the
    // article's place with the facing's turn the rod stood upright through the cast; the game's sp_shizue_rod_far 358 .. 370 holds it in the hand, swung forward
    // (its rest turn taken off: ult_wmodel_worn_now)
    // PT1221 (claim ult.master.spear-hand): Byleth's Areadbhar (forward smashes, forward and back air). Its folder has no motion of those moves (win2 / win2wait
    // only), so drawn at its place it stood in its rest pose, upright through his hand to the floor (the playtest of 2026-12-21, byleth-fox 1); its root joint
    // is HaveR, linked on his HaveR: the game's sp_master_fsmash 358 .. 400 holds it along the arm, over his head in the hold and level in the thrust
    { ULT_WK_MASTER_SPEAR, -1, "haver", "haver" },
    // PT1231b (claim ult.rockman.arm-article-draw): Mega Man's buster arm changing form or venting (rockman_rightarm, root HaveN), its HaveN on his ArmR.
    // Drawn at its place with no turn (its record's place, his ArmL, facing 0) it stood face on to the camera before his chest, a second buster sticking out
    // of him (the playtest of 2026-12-31, megaman-fox 7 and 8). On ArmR it matches the game's sp_rockman_nrm_usmash_dsmash 530 (muzzle and open vent); on
    // ArmL, HandR or HaveR, either way of turning, it did not
    { ULT_WK_ROCKMAN_ARM, -1, "armr", "haven" },
    { ULT_WK_SHIZUE_FISHINGROD, -1, "havel", "have" },   // (PB-U-PROPS-B, claim ult.props.held-needle: the sim's article is the Have joint on her left hand's)   // (PB-U-PROPS, claim ult.props.diddy-gun: the Popgun's Have on his left hand's)
};

static s32 linked_row(const Entity *e)
{
    for (u32 i = 0; i < sizeof kLinked / sizeof *kLinked; i++)
        if (kLinked[i].kind == e->art.kind && (kLinked[i].status < 0 || kLinked[i].status == ult_cart(e)->status)) return (s32)i;
    return -1;
}

static bool held_or_follow(const char *owner, const char *art);

// PB-U-GLOW (claim ult.duckhunt.gunman-model): the Wild Gunman's model (fighter/duckhunt/model/gunman) holds all five Gunmen, 17 meshes Hige_A .. C,
// Noppo_A .. D, Kurohuku_A .. D, Sombrelo_A .. C, Boss_A .. C, flat 8-bit figures, one pose each: A standing with the gun down, B side on aiming, C fallen,
// D (two of them) hands up. Drawn together they were one block of noise (ARTDRAW took it for a texture sheet). His four motions list no animation file
// (motion_list entries with no anims: no visibility track picks a pose), so the figure is the sim's WORK_ID_KIND (hige, noppo, kurofuku, sonburero, boss:
// ult_ft_duckhunt_art_gunman.inc) and the pose its status: READY A (the game's sp_duckhunt_gunair2 340: kind 2's black-suited Gunman standing, as Kurohuku_A),
// SHOOT B, DEAD C (by the poses, not compared with a frame). SM_ULT_GUNMANALL=1: all 17 meshes.
const char *ult_wmodel_vis_prefix(const Entity *e)
{
    static const char *const kGunman[5] = { "Hige_", "Noppo_", "Kurohuku_", "Sombrelo_", "Boss_" };
    const s32 k = ult_dhg_kind(e);
    if (k < 0 || k > 4 || SM_ENV_ONCE("SM_ULT_GUNMANALL")) return NULL;
    const s32 st = ult_cart(e)->status;
    static char buf[16];
    snprintf(buf, sizeof buf, "%s%c", kGunman[k], st == ULT_WS_GUNMAN_SHOOT ? 'B' : st == ULT_WS_GUNMAN_DEAD ? 'C' : 'A');
    return buf;
}

// PB-U-GLOW (claim ult.elight.bunshin-model): a Photon Edge clone (WEAPON_KIND_ELIGHT_BUNSHIN) is Mythra's body (no model folder of its own: ult_model.c
// loads model/body for "elight/bunshin") playing the clone's special_s<N>, drawn see-through: the game's sp_elight_art 507 .. 509 show a pale, faint
// Mythra at each slash in every record (not on alternate ones there). The opacity is by eye (tier 2).
f32 ult_wmodel_ghost_alpha(const Entity *e)
{
    if (e->art.kind != ULT_WK_ELIGHT_BUNSHIN) return 1.0F;
    return SM_ENV_ONCE("SM_ULT_GHOSTA") ? (f32)atof(SM_ENV_ONCE("SM_ULT_GHOSTA")) : 0.4F;
}

bool ult_wmodel_agent_drawn(s32 kind)
{
    for (u32 i = 0; i < sizeof kNotAgentModel / sizeof *kNotAgentModel; i++)
        if (kNotAgentModel[i].why && kNotAgentModel[i].kind == kind) return false;
    const char *ag = ult_article_kind_agent(kind), *us = ag ? strchr(ag, '_') : NULL;
    if (!us) return false;
    char own[32];
    if ((size_t)(us - ag) >= sizeof own) return false;
    memcpy(own, ag, (size_t)(us - ag));
    own[us - ag] = 0;
    return !held_or_follow(own, us + 1);   // (drawn on the owner's joint by kHeld, or with the owner's motion by kFollow)
}

const char *ult_wmodel_agent_model(s32 kind, char *owner, u32 nowner)
{
    if (SM_ENV_ONCE("SM_ULT_NOAGENTMODEL") || !ult_wmodel_agent_drawn(kind)) return NULL;
    const char *ag = ult_article_kind_agent(kind), *us = ag ? strchr(ag, '_') : NULL;
    if (!us || !us[1] || (u32)(us - ag) + 1 > nowner) return NULL;
    memcpy(owner, ag, (size_t)(us - ag));
    owner[us - ag] = 0;
    if (!strcmp(ag, "roy_sword")) return "roysword";   // (PB-U-PROPS-A: Roy's sword article's model folder is fighter/roy/model/roysword, not .../sword)
    return us + 1;
}

f32 ult_wmodel_pitch(const Entity *e)
{
    s32 k = e->art.kind;
    bool aim = k == ULT_WK_LINK_BOWARROW || k == ULT_WK_TOONLINK_BOWARROW || k == ULT_WK_YOUNGLINK_BOWARROW;   // (the others are not seen to point along their flight)
    if (!aim) return 0.0F;
    const UltArticle *a = ult_cart(e);
    f32 vx = a->speed[0], vy = a->speed[1];
    if (vx * vx + vy * vy < 1e-6F) return 0.0F;
    return atan2f(vy, vx < 0.0F ? -vx : vx);   // (the speed is in the world's axes: the angle from the horizontal, turned by the facing where it is applied)
}

// lua2cpp_link link_boomerang FLY / TURN init: the ROT_NORMAL energy's speed is (rot_speed, or flick_rot_speed for a flicked throw, degrees a frame,
// the tilt's rate, 0); the game's frames (pbne 486 .. 495) show the model face on, turning in the screen's plane, its top toward the flight. The tilt
// (angle_x -68 -> angle_x_turn -16 -> angle_x_back) is not applied: the frames show no foreshortening of the turning model. The phase is the match's
// tick, not the throw's (a presentation choice: nothing else depends on it).
f32 ult_wmodel_spin(const World *w, const Entity *e, f32 t)
{
    const s32 k = e->art.kind;
    const UltArticle *a = ult_cart(e);
    if (k == ULT_WK_MARIOD_DRCAPSULE) {
        // ref: lua2cpp_mariod drcapsule REGULAR exec (+0x7df0): Posture rot x += 22.092163 degrees a frame, from 0 at the throw: the turn the sim's hitbox arm
        // takes (ult_article.c), about the model's x. The held capsule of the side taunt (HAVED) does not turn. The phase is the capsule's own frame.
        if (a->status != ULT_WS_SHOT_REGULAR || SM_ENV_ONCE("SM_ULT_NOCAPSPIN")) return 0.0F;
        f32 r = 22.092163F * (a->frame + (t - (f32)w->tick));
        r -= 360.0F * floorf(r / 360.0F);
        return r * 0.017453292F;
    }
    if (k != ULT_WK_LINK_BOOMERANG && k != ULT_WK_TOONLINK_BOOMERANG && k != ULT_WK_YOUNGLINK_BOOMERANG) return 0.0F;
    if (a->status != ULT_WS_BOOM_FLY && a->status != ULT_WS_BOOM_TURN) return 0.0F;
    const f32 deg = ult_vl(w, e, "param_boomerang", a->pkw[2] ? "flick_rot_speed" : "rot_speed");
    f32 r = deg * t;
    r -= 360.0F * floorf(r / 360.0F);
    return r * 0.017453292F;
}

// The bombs' item models (item/<kind>/model/body) are drawn smaller in the game than the model's own size: 0.8 of it, read off the game's frames for Link's (the held
// bomb, sp_link_bomb 345 .. 378, and the flight, 395 .. 405: ours 1.2 .. 1.3 times as wide at the same camera) and Toon Link's (sp_toonlink_bomb 396 .. 399); Young Link's
// at 0.58 (sp_younglink_bomb 401 .. 410: ours 1.7 times as wide). The item's own scale is in its item params, which are not read; later in Toon Link's and Young Link's
// flights the game's bomb looks smaller still (a pulse before it goes off?), not modelled (claim ult.link.bomb-size).
f32 ult_wmodel_model_scale(s32 kind)
{
    if (SM_ENV_ONCE("SM_ULT_BOMB_FULLSIZE")) return 1.0F;
    if (kind == ULT_WK_LINK_BOMB || kind == ULT_WK_TOONLINK_BOMB) return 0.8F;
    if (kind == ULT_WK_YOUNGLINK_BOMB) return 0.58F;
    // R3-ULT-LOOKS (claim ult.entry.ball-scale): the entrance Poke Balls (Pikachu's, Pichu's, Jigglypuff's, Incineroar's, Greninja's: kind | 0x10000) at half their
    // model's size: Eden's frames of gfx_entry_pikachu_gekkouga 16 .. 22 and gfx_entry_gekkouga_pacman 14 .. 20 show each about half of ours at 1 on the same path
    // (fitted 0.5 .. 0.55; no scale track or parameter found). SM_ULT_BALL_FULLSIZE=1: as before
    if ((kind == 0x10051 || kind == 0x100E1 || kind == 0x100D6 || kind == 0x101BC || kind == 0x1013B) && !SM_ENV_ONCE("SM_ULT_BALL_FULLSIZE"))
        return SM_ENV_ONCE("SM_ULT_BALL_SCALE") ? (f32)atof(SM_ENV_ONCE("SM_ULT_BALL_SCALE")) : 0.5F;
    return 1.0F;
}

bool ult_wmodel_flip(s32 kind)
{
    // (Samus's and Dark Samus's Missiles too: their model's nose is its -z; drawn along the facing the homing Missile flew tail first, sp_samus_missile_n 348 .. 372 of
    // the game against ours, the playtest of 2026-12-19 samus-fox 2; claim ult.samus.missile-turn)
    if (kind == ULT_WK_SAMUS_MISSILE || kind == ULT_WK_SAMUSD_MISSILE || kind == ULT_WK_SAMUS_SUPERMISSILE || kind == ULT_WK_SAMUSD_SUPERMISSILE)
        return true;
    // (Bowser Jr.'s Mechakoopa: its item motions are laid out like a fighter's, +z forward; drawn without the turn it walked backwards, sp_koopajr_dwnhit2 408 of the game
    // against ours: R7-U-MECHAKOOPA)
    // (Villager's entrance house: its entry_l / entry_r clips set the house 10 behind him in his own frame (Base x -10 / +10, the owner's model x) with its door to
    // the camera; drawn without the turn it stood turned away, on his place, its side over him: the playtest of 2026-12-28, villager 1, against Eden's frames of
    // the match start; claim ult.entry.house-turn)
    return kind == ULT_WK_LINK_BOWARROW || kind == ULT_WK_TOONLINK_BOWARROW || kind == ULT_WK_YOUNGLINK_BOWARROW || kind == ULT_WK_KOOPAJR_MECHAKOOPA || kind == ULT_WK_MURABITO_HOUSE;
}

// The script models whose motion is their owner's motion kind (one entry each in their motion list, of the owner's names): Peach's and Daisy's Toad
// (fighter/<owner>/model/kinopio: special_n, special_n_hit, special_air_n, special_air_n_hit .., one animation d00specialn). The sim's article records
// no motion kind (0), so the first entry was drawn for the hit too. Their frame: models.c (claim ult.peach.toad-draw).
bool ult_wmodel_owner_motion(s32 kind)
{
    return kind == ULT_WK_PEACH_KINOPIO || kind == ULT_WK_DAISY_KINOPIO;
}

// The script models drawn in a fighter's frame (claim ult.peach.toad-draw): facing right the fighters' turn (+z along +x); facing left the fighters' turn for
// the Phantom, that of the right facing mirrored in x for Toad (each read off the game's frames). On the plain article turn (+z against the facing) Toad stood
// behind Peach with his back to the camera and Zelda's Phantom faced her instead of the way she faces (the 2026-12-19 playtest).
bool ult_wmodel_fighter_frame(s32 kind)
{
    return (ult_wmodel_owner_motion(kind) || (kind == ULT_WK_ZELDA_PHANTOM && !SM_ENV_ONCE("SM_ULT_PHANTOMROOT"))) && !SM_ENV_ONCE("SM_ULT_TOADROOT");
}

// Dr. Mario's entrance pill stack (WEAPON_KIND_MARIOD_CAPSULEBLOCK | 0x10000, claim ult.mariod.entry-capsuleblock): its one motion ("entry", no entry_l /
// entry_r) is drawn in the fighters' facing-right frame (+z along +x) whichever way he faces, which puts the stack's front face between him and the camera
// as the game's frames show it (he peeks out over the pills as they clear). In the plain article turn the stack stood behind him, edge on.
bool ult_wmodel_right_frame(s32 kind) { return kind == 0x100DB && !SM_ENV_ONCE("SM_ULT_CAPBLOCK_TURN"); }

// Held weapons: owner, the status they are held in, the article and the joints. Tier 4 for the folders (the archive), tier 3 for the joints (the
// article's own "Have" joint is the one a game script links to the owner's hand; which hand is read off the game's frames).
static const struct { const char *owner; s32 status; UltWmodelHeld h; } kHeld[] = {
    { "link",     UST_SPECIAL_N, { "bow", "havel", "have", false } },
    // (Toon Link and Young Link are left-handed: the bow is in the right hand, HaveR, the string drawn by the left; on HaveL it stood behind his head,
    // the playtest of 2026-12-05 and sp_toonlink_arrow 340 .. 355 of the game; claim ult.toonlink.bow-hand)
    { "toonlink", UST_SPECIAL_N, { "bow", "haver", "have", false } },
    { "younglink", UST_SPECIAL_N, { "bow", "haver", "have", false } },
    { "fox",      UST_SPECIAL_N, { "blaster", "haver", "have", false } },
    { "falco",    UST_SPECIAL_N, { "blaster", "haver", "have", false } },
    { "wolf",     UST_SPECIAL_N, { "blaster", "haver", "have", false } },
    // round 32d: held weapons by archive folder (tier 4) and joint (tier 3): the article's own "Have" joint on the owner's right hand. UNMEASURED: which hand and
    // which status holds them is a guess from the move names (the game's camera at these moves was too far to judge), see effects-lessons round 32d.
    { "szerosuit", UST_SPECIAL_N, { "paralyzer", "haver", "have", false } },
    // (Snake's C4 was a row here, held through SPECIAL_LW; PB-U-ARTDRAW: the sim's C4 weapon is drawn instead, on the hand in START (kLinked) and planted after)
    // PB-MARIO-B: Mario's Cape (claim ult.mario.cape-model): WEAPON_KIND_MARIO_MANTLE has no status code of its own (lua2cpp_mario lists none); game_specials
    // makes it on the side special's first frame and SPECIAL_S exit removes it (remove_exist(GENERATE_ARTICLE_MANTLE)). Its model is laid out in Mario's
    // model space (its Have joint rests at his Bust's place, 0 7.85 0.03) and its motions are special_s / special_air_s, of his own motions' names. The joint it
    // rides is his HaveL (tier 3, the game's frames pbmb_fx 393 .. 410 at both facings: on Bust or HaveR the cape hangs from his chest or swings behind him).
    { "mario",    UST_SPECIAL_S, { "mantle", "havel", "have", true } },
    // Dr. Mario's Super Sheet (PB-W-U-DRMARIO, claim ult.mariod.sheet-model): the same arrangement as Mario's Cape. game_specials / game_specialairs make
    // FIGHTER_MARIOD_GENERATE_ARTICLE_DRMANTLE on frame 0 and remove it on 34 and SPECIAL_S exit; fighter/mariod/model/drmantle is a whole model in the archive (a
    // sheet with its own texture, MantleB / BL / L / BR / R chains under Have) and its motions are d01specials / d01specialairs. It was skipped as "a cape of the
    // body model" because the extraction cache held only its skeleton (a file is extracted when first read). The hand is his HaveR, not Mario's HaveL (tier 3:
    // sp_mariod_sheet 388 .. 416 of the game, facing left; on HaveL the sheet hung to the floor behind him where the game's is raised over his head).
    { "mariod",   UST_SPECIAL_S, { "drmantle", "haver", "have", true } },
    // PB-NOTES2-B: Kirby's Final Cutter blade (WEAPON_KIND_KIRBY_FINALCUTTER, no status code of its own: claim ult.kirby.cutter-model). game_specialhi / game_specialairhi make
    // it on frame 0 and change its motion with each of his (special_hi, special_hi2 .. 4: his own motion names; the air scripts ask for the same ground ones), and each of
    // SPECIAL_HI .. HI4's end removes it unless the next is one of them (FIGHTER_KIRBY_STATUS_KIND_SPECIAL_HI2 .. 4 = 0x1FC .. 0x1FE). The hand is read off the game's frames.
    { "kirby",    UST_SPECIAL_HI, { "finalcutter", "haver", "have", true } },
    { "kirby",    0x1FC, { "finalcutter", "haver", "have", true } },
    { "kirby",    0x1FD, { "finalcutter", "haver", "have", true } },
    { "kirby",    0x1FE, { "finalcutter", "haver", "have", true } },
    // PB-OPEN-G: Kirby's Hammer Flip hammer (FIGHTER_KIRBY_GENERATE_ARTICLE_HAMMER, a script article with no status code: claim ult.kirby.hammer-model).
    // game_specialsstart / game_specialairsstart make it on frame 0; the hold statuses (SPECIAL_S_WAIT .. LANDING, 0x1F3 .. 0x1FA) keep it; the swings
    // remove it (ult_wmodel_held_gone). Its one joint is its Have; the hand is read off the game's frames.
    // PT-U-MISC1 (claim ult.dedede.jethammer-model): King Dedede's Jet Hammer (FIGHTER_DEDEDE_GENERATE_ARTICLE_JETHAMMER, made by game_speciallwstart /
    // game_specialairlwstart on frame 0; no status code, not in the sim). His down special's motions hide his own hammer (the body's Hammer1 .. 3 meshes), so
    // without it he swung nothing (the 2026-12-19 playtest). fighter/dedede/model/jethammer: Root, Have, Hammer, Jet1 .. 9; its motions are win3 only. Held
    // through SPECIAL_LW and FIGHTER_DEDEDE_STATUS_KIND_SPECIAL_LW_WAIT .. ATTACK (0x1FB .. 0x203). Its Have at rest on his HaveR (link_rest), as the game's
    // sp_dedede_lw_charge 460 holds it over his shoulder; posed onto the hand its head stood at his hand, face to the camera; on HaveL, behind him.
    { "dedede",   UST_SPECIAL_LW, { "jethammer", "haver", "have", false, true } },
    { "dedede",   0x1FB, { "jethammer", "haver", "have", false, true } },
    { "dedede",   0x1FC, { "jethammer", "haver", "have", false, true } },
    { "dedede",   0x1FD, { "jethammer", "haver", "have", false, true } },
    { "dedede",   0x1FE, { "jethammer", "haver", "have", false, true } },
    { "dedede",   0x1FF, { "jethammer", "haver", "have", false, true } },
    { "dedede",   0x200, { "jethammer", "haver", "have", false, true } },
    { "dedede",   0x201, { "jethammer", "haver", "have", false, true } },
    { "dedede",   0x202, { "jethammer", "haver", "have", false, true } },
    { "dedede",   0x203, { "jethammer", "haver", "have", false, true } },
    // PT1221 (claim ult.shizue.net-draw): Isabelle's grab net (fighter/shizue/model/butterflynet; no weapon in the sim, her catch statuses' code makes it): Villager's
    // net's rule (ult_article_props_defs.inc: at his Trans, the net's motion of his motion's kind, catch / catch_dash / catch_turn / catch_pull / catch_wait). Not drawn
    // before (the playtest of 2026-12-21, isabelle-fox 9); the game's sp_shizue_moves_fx 1760 shows it in her hand
    { "shizue",   UST_CATCH, { "butterflynet", "haver", "have", true, false, true } },
    { "shizue",   UST_CATCH_PULL, { "butterflynet", "haver", "have", true, false, true } },
    { "shizue",   0x39, { "butterflynet", "haver", "have", true, false, true } },
    { "shizue",   UST_CATCH_DASH_PULL, { "butterflynet", "haver", "have", true, false, true } },
    { "shizue",   0x3B, { "butterflynet", "haver", "have", true, false, true } },
    { "shizue",   UST_CATCH_WAIT, { "butterflynet", "haver", "have", true, false, true } },
    { "shizue",   0x3D, { "butterflynet", "haver", "have", true, false, true } },
    // PT1231b: and through the throws (THROW 0x40: the net's throw_f / _b / _hi / _lw clips, the game's sp_shizue_pt1231 frames hold it over the thrown fighter);
    // not listed, the net vanished as each throw began (the playtest of 2026-12-31, isabelle-fox 5)
    { "shizue",   UST_THROW, { "butterflynet", "haver", "have", true, false, true } },
    { "kirby",    UST_SPECIAL_S, { "hammer", "haver", "have", false } },
    { "kirby",    0x1F3, { "hammer", "haver", "have", false } },
    { "kirby",    0x1F4, { "hammer", "haver", "have", false } },
    { "kirby",    0x1F5, { "hammer", "haver", "have", false } },
    { "kirby",    0x1F6, { "hammer", "haver", "have", false } },
    { "kirby",    0x1F7, { "hammer", "haver", "have", false } },
    { "kirby",    0x1F8, { "hammer", "haver", "have", false } },
    { "kirby",    0x1F9, { "hammer", "haver", "have", false } },
    { "kirby",    0x1FA, { "hammer", "haver", "have", false } },
    { "kirby",    0x1FB, { "hammer", "haver", "have", false } },
    // PB-E6-INK: Inkling's smash weapons (claim ult.inkling.smash-articles): the Octobrush, the Blaster and the Slosher are script articles with no status code
    // (lua2cpp_inkling has none for them). game_attacks4 / game_attackhi4 / game_attacklw4 make them on frame 0 and change their motion (attack_s4_s,
    // attack_hi4, attack_lw4; the hold scripts to the _charge motions); the START, HOLD and attack statuses' ends remove them unless the next is one of the three
    // (ATTACK_S4_START 0x2D, HOLD 0x2E, S4 0x2F; LW4 0x30 .. 0x32; HI4 0x33 .. 0x35; REBOUND_STOP's end removes all). The brush is in her right hand in the game's
    // frames (sp_inkling_moves_fx 667), the blaster in her left (748 .. 756; on HaveR it lay upside down); the slosher's hand is not checked. Their motions
    // carry her motion kinds: by kind, else by length (the charge loops). The scripts make them unlinked; the brush's motion is laid out in her model space
    // (model_space, PB-U-INKLING: on the hand it hung down in front of her in the wind-up where the game's is raised over her head, sp_inkling_moves_fx 656).
    // The blaster and the slosher drawn that way lay on the floor: they sit on the hand by the link rule (link_rest), off the game's (claim
    // ult.inkling.smash-articles).
    // Snake's forward smash launcher (fighter/snake/model/rpg7; the game makes it as an item, kind 401, from the start to the attack's end: sp_snake_fsmash_fx 345 .. 410;
    // the sim makes none, so nothing was drawn: the playtest of 2026-12-19, snake-fox 3). On his shoulder by its Have2 joint on his right hand (tier 3:
    // the game's frames 352 .. 392, against Have1, Have3 and the left hand; claim ult.snake.rpg7-model). Its one motion "start" is not played.
    { "snake",    UST_ATTACK_S4_START, { "rpg7", "haver", "have2", false } },
    { "snake",    UST_ATTACK_S4_HOLD, { "rpg7", "haver", "have2", false } },
    { "snake",    UST_ATTACK_S4, { "rpg7", "haver", "have2", false } },
    // PT1221-INKKROOL (claim ult.krool.blunderbuss-model): K. Rool's Blunderbuss and pirate hat. SPECIAL_N's main makes both (Article.generate(PIRATEHAT / BLUNDERBUSS,
    // false): unlinked) and the ends of SPECIAL_N .. SPECIAL_N_SPIT (0x1DC, 0x1E1 .. 0x1E5) remove them unless the next is one of them; the sim makes neither (the probe
    // lists them as items 418 / 419, which the suite drops), so nothing was in his hands and no hat on his head while his crown was hidden (the playtest of
    // 2026-12-21, kingkrool-fox 1). The gun's motions (fire, suction, loop, end, swallow, spit_f / _hi / _b) are his own motions' names less special_n_ /
    // special_air_n_ (ult_wmodel_held_motion); unlinked, laid out in his model space. The hat has one bone, Rot, whose rest is his Crown1's (its 0.3229 turn is
    // Crown1's): it rides that joint, shown while his crown set is hidden (models.c, the expression scripts' set_visibility_whole(PIRATEHAT) with crown_hide)
    { "krool",    UST_SPECIAL_N, { "blunderbuss", "haver", "have", false, false, true } },
    { "krool",    UST_SPECIAL_N, { "piratehat", "crown1", "rot", false, false, false } },
    { "krool",    0x1E1, { "blunderbuss", "haver", "have", false, false, true } },
    { "krool",    0x1E1, { "piratehat", "crown1", "rot", false, false, false } },
    { "krool",    0x1E2, { "blunderbuss", "haver", "have", false, false, true } },
    { "krool",    0x1E2, { "piratehat", "crown1", "rot", false, false, false } },
    { "krool",    0x1E3, { "blunderbuss", "haver", "have", false, false, true } },
    { "krool",    0x1E3, { "piratehat", "crown1", "rot", false, false, false } },
    { "krool",    0x1E4, { "blunderbuss", "haver", "have", false, false, true } },
    { "krool",    0x1E4, { "piratehat", "crown1", "rot", false, false, false } },
    { "krool",    0x1E5, { "blunderbuss", "haver", "have", false, false, true } },
    { "krool",    0x1E5, { "piratehat", "crown1", "rot", false, false, false } },
    { "inkling",  0x2D, { "brush", "haver", "have", true, true, true } },
    { "inkling",  0x2E, { "brush", "haver", "have", true, true, true } },
    { "inkling",  0x2F, { "brush", "haver", "have", true, true, true } },
    { "inkling",  0x33, { "blaster", "havel", "have", true, true, false } },
    { "inkling",  0x34, { "blaster", "havel", "have", true, true, false } },
    { "inkling",  0x35, { "blaster", "havel", "have", true, true, false } },
    { "inkling",  0x30, { "slosher", "haver", "have", true, true, false } },
    { "inkling",  0x31, { "slosher", "haver", "have", true, true, false } },
    { "inkling",  0x32, { "slosher", "haver", "have", true, true, false } },
};

// Inkling's squid form (claim ult.inkling.squid-form, PB-U-INKLING). The game makes the squid article (FIGHTER_INKLING_GENERATE_ARTICLE_SQUID, fighter/inkling/
// model/squid; its motions carry her motion kinds, _r / _l by her facing) and her game scripts hide her body (VisibilityModule::set_whole) and show the squid
// (ArticleModule::set_visibility_whole) over frame windows: the squid turns into her and back, so its window outlasts the body's. Read off lua2cpp_inkling's
// game scripts (frame() lines; the _r scripts, the _l ones the same): dash body 0 .. 12 squid .. 18; turn_dash 1 .. 14 / 1 .. 20; run all; run_brake (from a
// hidden run) .. 3 / .. 10; turn_run from 20; fall_special all; landing_fall_special squid .. 18; escape 1 .. 10 / 1 .. 19, escape_f / _b 1 .. 10 / 1 .. 16;
// escape_air / _slide 12 .. 30 / 6 .. 43; attack_dash (from the run) .. 1 / .. 6; catch_dash .. 1 / .. 8, catch_turn .. 1 / .. 9; throw_b 13 .. 43 / 9 .. 51,
// throw_hi 12 .. 30 / 7 .. 35; the up special's start from 5 and its jump, top and ceiling all, its landing squid .. 20; the ink charge's start from 2, charge
// all, end squid .. 15 (no set_whole there: the game's frames of sp_inkling_ink_empty show no body in the charge and the body out again by the end's frame 8;
// the end's 4 is by eye). The sim leaves the scripts' hides out (the squid article is simulated since PT1219 round 7, claim ult.r7.inkling-squid, but not drawn by the articles' pass), so the
// windows are drawn here: presentation only, a status left early ends them (the game's own end of an interrupted window is not read).
typedef struct { const char *motion, *squid; f32 b0, b1, s0, s1; } SquidWin;
#define SQ_ALL 1e9F
static const SquidWin kSquid[] = {
    { "dash", "dash_r", 0, 12, 0, 18 },
    { "turn_dash", "turn_dash_r", 1, 14, 1, 20 },
    { "run", "run", 0, SQ_ALL, 0, SQ_ALL },
    { "run_brake", "run_brake_r", 0, 3, 0, 10 },
    { "turn_run", "turn_run", 20, SQ_ALL, 20, SQ_ALL },
    { "fall_special", "fall_special", 0, SQ_ALL, 0, SQ_ALL },
    { "fall_special_f", "fall_special_f", 0, SQ_ALL, 0, SQ_ALL },
    { "fall_special_b", "fall_special_b", 0, SQ_ALL, 0, SQ_ALL },
    { "landing_fall_special", "landing_fall_special", 0, 0, 0, 18 },
    { "landing_fall_special_l", "landing_fall_special", 0, 0, 0, 18 },
    { "escape", "escape", 1, 10, 1, 19 },
    { "escape_f", "escape_f", 1, 10, 1, 16 },
    { "escape_b", "escape_b", 1, 10, 1, 16 },
    { "escape_air", "escape_air", 12, 30, 6, 43 },
    { "escape_air_slide", "escape_air_slide", 12, 30, 6, 43 },
    { "attack_dash", "attack_dash_r", 0, 1, 0, 6 },
    { "catch_dash", "catch_dash", 0, 1, 0, 8 },
    { "catch_turn", "catch_turn", 0, 1, 0, 9 },
    { "throw_b", "throw_b_r", 13, 43, 9, 51 },
    { "throw_hi", "throw_hi_r", 12, 30, 7, 35 },
    { "special_hi_start_r", "hi_start_r", 5, SQ_ALL, 5, SQ_ALL },
    { "special_hi_start_l", "hi_start_r", 5, SQ_ALL, 5, SQ_ALL },
    { "special_air_hi_start_r", "hi_start_r", 5, SQ_ALL, 5, SQ_ALL },
    { "special_air_hi_start_l", "hi_start_r", 5, SQ_ALL, 5, SQ_ALL },
    { "special_hi_jump_squid_r", "hi_jump_r", 0, SQ_ALL, 0, SQ_ALL },
    { "special_hi_jump_squid_l", "hi_jump_r", 0, SQ_ALL, 0, SQ_ALL },
    { "special_hi_top_squid_r", "hi_top_r", 0, SQ_ALL, 0, SQ_ALL },
    { "special_hi_top_squid_l", "hi_top_r", 0, SQ_ALL, 0, SQ_ALL },
    { "special_hi_ceil_squid_r", "hi_stop_ceil_r", 0, SQ_ALL, 0, SQ_ALL },
    { "special_hi_landing_r", "hi_landing_r", 0, 0, 0, 20 },
    { "special_hi_landing_l", "hi_landing_r", 0, 0, 0, 20 },
    { "special_ink_charge_start", "special_ink_charge_start_r", 2, SQ_ALL, 2, SQ_ALL },
    { "special_ink_charge", "special_ink_charge_r", 0, SQ_ALL, 0, SQ_ALL },
    { "special_ink_charge_end", "special_ink_charge_end_r", 0, 4, 0, 15 },
};

bool ult_wmodel_inkling_squid(u64 motion, f32 frame, bool *body_hidden, u64 *squid_motion)
{
    static u64 kind[sizeof kSquid / sizeof *kSquid], sq[sizeof kSquid / sizeof *kSquid];
    if (!kind[0])
        for (u32 i = 0; i < sizeof kSquid / sizeof *kSquid; i++) kind[i] = ult_hash40(kSquid[i].motion), sq[i] = ult_hash40(kSquid[i].squid);
    *body_hidden = false;
    for (u32 i = 0; i < sizeof kSquid / sizeof *kSquid; i++) {
        if (kind[i] != motion) continue;
        *body_hidden = frame >= kSquid[i].b0 && frame < kSquid[i].b1;
        *squid_motion = sq[i];
        return frame >= kSquid[i].s0 && frame < kSquid[i].s1;
    }
    return false;
}

static f32 s_ink_tab[8][3];
static u32 s_ink_tab_n;
void ult_wmodel_set_ink_colours(const f32 (*rgb)[3], u32 n)
{
    s_ink_tab_n = n > 8 ? 8 : n;
    for (u32 i = 0; i < s_ink_tab_n; i++) s_ink_tab[i][0] = rgb[i][0], s_ink_tab[i][1] = rgb[i][1], s_ink_tab[i][2] = rgb[i][2];
}

bool ult_wmodel_ink_colour(s32 costume, f32 out[3])
{
    if (!s_ink_tab_n) return false;
    const u32 k = (u32)(costume < 0 ? 0 : costume) % s_ink_tab_n;
    out[0] = s_ink_tab[k][0], out[1] = s_ink_tab[k][1], out[2] = s_ink_tab[k][2];
    return true;
}

// The hammer's removal (kirby game scripts, ArticleModule::remove_exist HAMMER): frame 54 of the swings special_s / special_s_s / special_air_s /
// special_air_s_s and frame 56 of the full-charge ones special_s_max / special_air_s_max.
bool ult_wmodel_held_gone(const char *article, u64 motion_kind, f32 frame)
{
    if (strcmp(article, "hammer") != 0) return false;
    static u64 k54[4], k56[2];
    if (!k54[0]) {
        k54[0] = ult_hash40("special_s"), k54[1] = ult_hash40("special_s_s"), k54[2] = ult_hash40("special_air_s"), k54[3] = ult_hash40("special_air_s_s");
        k56[0] = ult_hash40("special_s_max"), k56[1] = ult_hash40("special_air_s_max");
    }
    for (u32 i = 0; i < 4; i++)
        if (motion_kind == k54[i]) return frame >= 54.0F;
    for (u32 i = 0; i < 2; i++)
        if (motion_kind == k56[i]) return frame >= 56.0F;
    return false;
}

// K. Rool's Blunderbuss (claim ult.krool.blunderbuss-model): his status code changes its motion with his own (SPECIAL_N main: the gun's FIRE status plays "fire";
// SUCTION, LOOP, END, SWALLOW the same; SPIT picks spit_f / spit_hi / spit_b by SPIT_TYPE), and his motions are special_n_<name> / special_air_n_<name>: the
// gun's motion is his less that prefix (the air ones too: the gun has one list).
u64 ult_wmodel_held_motion(const char *article, u64 owner_kind)
{
    if (strcmp(article, "blunderbuss") != 0) return 0;
    static const char *const kGun[8] = { "fire", "suction", "loop", "end", "swallow", "spit_f", "spit_hi", "spit_b" };
    static u64 own[8][2], art[8];
    if (!art[0])
        for (u32 i = 0; i < 8; i++) {
            char g[40], a[40];
            snprintf(g, sizeof g, "special_n_%s", kGun[i]), snprintf(a, sizeof a, "special_air_n_%s", kGun[i]);
            own[i][0] = ult_hash40(g), own[i][1] = ult_hash40(a), art[i] = ult_hash40(kGun[i]);
        }
    for (u32 i = 0; i < 8; i++)
        if (owner_kind == own[i][0] || owner_kind == own[i][1]) return art[i];
    return 0;
}

// Fox's, Falco's and Wolf's blaster unfolds: the game scripts of the neutral special change the article's motion (ArticleModule::change_motion
// BLASTER): open at frame 4 of special_n_start (Wolf: 2 of special_n), loop at frame 4 of each special_n_loop, close at special_n_end's start (Falco: frame 1;
// Wolf: 38 of special_n), the air forms the same. The draw picked the motion by the owner's motion's length, so the blaster stayed folded, small and flat
// against the hand (PT1228 Fox / Falco note; claim ult.blaster.motion). Before the first change of a motion the last one holds: folded at the start, open
// through the loop. Returns the article motion's hash and its frame; 0 if the owner's motion has no such change.
u64 ult_wmodel_blaster_motion(const char *owner, u64 owner_kind, f32 owner_frame, f32 *frame)
{
    if (strcmp(owner, "fox") && strcmp(owner, "falco") && strcmp(owner, "wolf")) return 0;
    const bool wolf = !strcmp(owner, "wolf");
    typedef struct { const char *own; f32 at; const char *art; } Change;
    static const Change kFox[] = { { "special_n_start", 4.0F, "open" }, { "special_air_n_start", 4.0F, "open" }, { "special_n_loop", 4.0F, "loop" },
                                   { "special_air_n_loop", 4.0F, "loop" }, { "special_n_end", 0.0F, "close" }, { "special_air_n_end", 0.0F, "close" } };
    static const Change kWolf[] = { { "special_n", 2.0F, "open" }, { "special_air_n", 2.0F, "open" }, { "special_n", 38.0F, "close" }, { "special_air_n", 38.0F, "close" } };
    const Change *t = wolf ? kWolf : kFox;
    const u32 n = wolf ? 4u : 6u;
    const f32 end_at = !strcmp(owner, "falco") ? 1.0F : 0.0F;
    const char *art = NULL;
    f32 at = 0.0F;
    bool mine = false;
    for (u32 i = 0; i < n; i++) {
        if (ult_hash40(t[i].own) != owner_kind) continue;
        mine = true;
        const f32 a = !strcmp(t[i].art, "close") && !wolf ? end_at : t[i].at;
        if (owner_frame >= a && (!art || a >= at)) art = t[i].art, at = a;
    }
    if (!mine) return 0;
    if (!art) {   // (before the motion's first change: the last one's end holds)
        const bool loop = owner_kind == ult_hash40("special_n_loop") || owner_kind == ult_hash40("special_air_n_loop");
        *frame = 1e6F;   // (clamped to the motion's last frame by the draw)
        return ult_hash40(loop ? "open" : "close");
    }
    *frame = owner_frame - at;
    return ult_hash40(art);
}

// Toon Link's and Young Link's bow is hidden by their expression scripts (ArticleModule::set_visibility_whole BOW): expression_specialnstart /
// _specialairnstart hide it to frame 4, expression_specialnend / _specialairnend from frame 25 (Toon Link) / 22 (Young Link), as he puts it away
// (claim ult.toonlink.bow-hand). Link's scripts have no such call.
bool ult_wmodel_held_hidden(const char *owner, const char *article, u64 motion_kind, f32 frame)
{
    if (strcmp(article, "bow") != 0) return false;
    const bool toon = !strcmp(owner, "toonlink"), young = !strcmp(owner, "younglink");
    if (!toon && !young) return false;
    static u64 st[2], en[2];
    if (!st[0]) {
        st[0] = ult_hash40("special_n_start"), st[1] = ult_hash40("special_air_n_start");
        en[0] = ult_hash40("special_n_end"), en[1] = ult_hash40("special_air_n_end");
    }
    if (motion_kind == st[0] || motion_kind == st[1]) return frame < 4.0F;
    if (motion_kind == en[0] || motion_kind == en[1]) return frame >= (toon ? 25.0F : 22.0F);
    return false;
}

u64 ult_wmodel_ground_kind(u64 kind)
{
    static u64 pair[4][2];
    if (!pair[0][0]) {
        static const char *const kAir[4][2] = { { "special_air_hi", "special_hi" }, { "special_air_hi2", "special_hi2" }, { "special_air_hi3", "special_hi3" },
                                                { "special_air_hi4", "special_hi4" } };
        for (u32 i = 0; i < 4; i++) pair[i][0] = ult_hash40(kAir[i][0]), pair[i][1] = ult_hash40(kAir[i][1]);
    }
    for (u32 i = 0; i < 4; i++)
        if (pair[i][0] == kind) return pair[i][1];
    return kind;
}

u32 ult_wmodel_held(const char *owner, s32 status, UltWmodelHeld out[2])
{
    u32 n = 0;
    for (u32 i = 0; i < sizeof kHeld / sizeof *kHeld && n < 2; i++)
        if ((status < 0 || kHeld[i].status == status) && !strcmp(kHeld[i].owner, owner)) out[n++] = kHeld[i].h;
    return n;
}

// A copying Kirby's held weapon (PB-U-KIRBY, claim ult.kirby.copy-held): the donor's special N makes the donor's own article for Kirby (the game's trace of
// sp_kirby_copy_link lists a second link_bow, owner 0, from the copied move on; sp_kirby_copy_fox a fox_blaster at 543), drawn from the donor's folder on the
// same joints as the donor's. Kirby's status is FIGHTER_KIRBY_STATUS_KIND_<DONOR>_SPECIAL_N where the donor's is SPECIAL_N. *donor: the folder's owner.
// SM_ULT_KCOPY_NOHELD=1 turns it off.
u32 ult_lua_cval(const char *name, bool *ok);
u32 ult_wmodel_held_kirby(const World *w, const Entity *e, const char **donor, UltWmodelHeld out[2])
{
    const UltChar *d = ult_kirby_donor(w, e);
    if (!d || !d->base.name || SM_ENV_ONCE("SM_ULT_KCOPY_NOHELD")) return 0;
    char nm[96];
    u32 q = (u32)snprintf(nm, sizeof nm, "FIGHTER_KIRBY_STATUS_KIND_");
    for (const char *p = d->base.name; *p && q + 12 < sizeof nm; p++) nm[q++] = (char)(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
    snprintf(nm + q, sizeof nm - q, "_SPECIAL_N");
    bool ok = false;
    const u32 st = ult_lua_cval(nm, &ok);
    if (!ok || (u32)ult_cext(e)->status != st) return 0;
    *donor = d->base.name;
    return ult_wmodel_held(d->base.name, UST_SPECIAL_N, out);
}

// Motion-follow articles (claim ult.model.motion-follow-article; PB-E3-SI). The whip (fighter/<owner>/model/whip, a chain of 27 Hookshot joints under its
// Have) is made with the fighter and never removed; the game's trace (the probe's item 0x1AD / 0x1BE) shows its motion equal to the owner's motion kind and
// visible exactly while its motion list holds that kind (jab, tilts but the down tilt, smashes, dash attack, the aerials but the down air and their
// landings, up special, up throw, the air grab, taunts, entry, guard), else motion 0x75112ae3c and hidden; while shown its place is the owner's own
// (relative 0, 0 over sp_simon_m_ftilt 441 .. 449): its motions are laid out in the owner's model space. Every sp_simon_* / sp_richter_* recording agrees.
// The chain's own physics (PhysicsModule::set_2nd_status CRAW_MOVE in the whip's game scripts, WeaponSpecializer_SimonWhip node fixes) is not run:
// the motion's keys are drawn (divergence ult.simon.whip-physics).
// PB-E12-SAMUS (claim ult.vfx.follow-fx-only): fx_only articles are not drawn from this table (the frontend draws them its own way) but their effect scripts run by the
// owner's motion kind and frame, and their joints are posed as a follow article's: Samus's and Dark Samus's grapple beam (models.c ult_draw_gbeam; its agent's effect_catch,
// _catchdash, _catchturn, _aircatch, _throw*: SAMUS_GBEAM, _CATCH, _LIGHTNING x4 on its rope's joints, _FLASH, _VANISH).
static const struct { const char *owner, *art; bool fx_only; } kFollow[] = {
    { "simon", "whip", false },
    { "richter", "whip", false },
    { "samus", "gbeam", true },
    { "samusd", "gbeam", true },
    // PB-W-UFX-MISSING (claim ult.vfx.szerosuit-whip-scripts): Zero Suit Samus's Plasma Whip (szerosuit_whip, made by her motion scripts and drawn as a script article,
    // models.c ult_draw_script_wmodel) has an effect script per owner's motion (up smash, side special, neutral air, up special, the grabs): SZERO_WHIP / _FLASH and the
    // GBEAM_LIGHTNING runs on its chain's joints, the fx sweep's largest weapon group (77 rows). Its scripts run by the owner's motion kind and frame where the agent lists one.
    { "szerosuit", "whip", true },
};

// The grapple beam's life in the owner's motions (the expression scripts' set_visibility_whole(7, true) .. remove_exist, claim ult.samus.gbeam-model): catch 7 .. 46,
// catch_dash 15 .. 48, catch_turn 7 .. 46, air_catch 8 .., throw_f all, throw_b .. 45, throw_lw .. 58; none in throw_hi, catch_pull, catch_wait, nor in a motion that is not a grab:
// the beam's agent lists a script for its throw_hi that the game never plays (no flash in sp_samus_pummel_throw_u's throw). Shared by the draw (models.c) and the effect scripts.
static bool gbeam_win(u64 motion, f32 *lo, f32 *hi)
{
    static const char *const kName[] = { "catch", "catch_dash", "catch_turn", "air_catch", "throw_f", "throw_b", "throw_lw" };
    static const f32 kWin[][2] = { { 7, 46 }, { 15, 48 }, { 7, 46 }, { 8, 1000 }, { 0, 1000 }, { 0, 45 }, { 0, 58 } };
    for (u32 i = 0; i < sizeof kName / sizeof *kName; i++)
        if (motion == ult_hash40(kName[i])) return *lo = kWin[i][0], *hi = kWin[i][1], true;
    return false;
}

bool ult_wmodel_gbeam_window(u64 motion, f32 frame)
{
    f32 lo, hi;
    return gbeam_win(motion, &lo, &hi) && frame >= lo && frame < hi;
}

// The effect scripts of the beam run from the motion's start (the article is made at frame 0: its catch_dash script starts its lightning at frame 11, the visible rope at 15) to
// the beam's removal: the frames the script walk advanced over, (pf, cf] (pf < 0: from the start), begin before the window's end
bool ult_wmodel_gbeam_window_span(u64 motion, f32 pf, f32 cf)
{
    f32 lo, hi;
    (void)cf;
    return gbeam_win(motion, &lo, &hi) && (pf < 0.0F ? 0.0F : pf) < hi;
}

bool ult_wmodel_follow_fx_only(const char *owner, const char *art)
{
    for (u32 i = 0; i < sizeof kFollow / sizeof *kFollow; i++)
        if (kFollow[i].fx_only && !strcmp(kFollow[i].owner, owner) && !strcmp(kFollow[i].art, art)) return true;
    return false;
}

// The stage's colour correction for the frame being drawn (linear rgb; NULL: none), the colour of the stage's effect sets (ult_vfx.h)
static f32 s_stage_tint[3];
static bool s_stage_tint_on;
void ult_vfx_set_stage_tint(const f32 *rgb)
{
    s_stage_tint_on = rgb != NULL;
    if (rgb) memcpy(s_stage_tint, rgb, sizeof s_stage_tint);
}

bool ult_vfx_stage_tint(f32 out[3])
{
    if (s_stage_tint_on) memcpy(out, s_stage_tint, sizeof s_stage_tint);
    return s_stage_tint_on;
}

// The frontend's hook for the follow articles' joints (ult_vfx.h ult_vfx_set_art_joint_fn)
static UltVfxArtJointFn s_artj_fn;
void ult_vfx_set_art_joint_fn(UltVfxArtJointFn fn) { s_artj_fn = fn; }
UltVfxArtJointFn ult_wmodel_art_joint_fn(void) { return s_artj_fn; }

static bool held_or_follow(const char *owner, const char *art)
{
    for (u32 i = 0; i < sizeof kHeld / sizeof *kHeld; i++)
        if (!strcmp(kHeld[i].owner, owner) && !strcmp(kHeld[i].h.article, art)) return true;
    for (u32 i = 0; i < sizeof kFollow / sizeof *kFollow; i++)
        if (!strcmp(kFollow[i].owner, owner) && !strcmp(kFollow[i].art, art)) return true;
    return false;
}

u32 ult_wmodel_follow(const char *owner, const char *out[2])
{
    u32 n = 0;
    for (u32 i = 0; i < sizeof kFollow / sizeof *kFollow && n < 2; i++)
        if (!strcmp(kFollow[i].owner, owner)) out[n++] = kFollow[i].art;
    return n;
}

// The agent rule's folders of an owner (kinds 0 .. 1023 with a def; built once)
static u32 agent_folders(const char *owner, const char **out, u32 max)
{
    static struct { const char *agent; u8 olen; } s_all[256];
    static u32 s_n = 0xFFFFFFFFu;
    if (s_n == 0xFFFFFFFFu) {
        s_n = 0;
        for (s32 k = 0; k < 1024 && s_n < 256; k++) {
            const char *ag = ult_article_kind_agent(k), *us = ag ? strchr(ag, '_') : NULL;
            if (!us || !ult_wmodel_agent_drawn(k)) continue;
            s_all[s_n].agent = ag, s_all[s_n].olen = (u8)(us - ag), s_n++;
        }
    }
    u32 n = 0;
    const size_t ol = strlen(owner);
    for (u32 i = 0; i < s_n && n < max; i++)
        if (s_all[i].olen == ol && !strncmp(s_all[i].agent, owner, ol)) out[n++] = s_all[i].agent + ol + 1;
    return n;
}

u32 ult_wmodel_preload(const char *owner, const char *out[16])
{
    if (!strcmp(owner, "pikmin")) {   // (the Pikmin's five colours: fighter/pikmin/model/<r y b w v>, claim ult.model.pikmin-colours)
        static const char *const kCol[5] = { "r", "y", "b", "w", "v" };
        for (u32 i = 0; i < 5; i++) out[i] = kCol[i];
        return 5;
    }
    if (!SM_ENV_ONCE("SM_ULT_NOAGENTMODEL")) {   // (the agent rule's folders first: claim ult.model.agent-folder)
        u32 n = agent_folders(owner, out, 10);
        const char *rest[6];
        u32 nr = ult_wmodel_preload6(owner, rest);
        for (u32 i = 0; i < nr; i++) {
            bool have = false;
            for (u32 k = 0; k < n; k++) have = have || !strcmp(out[k], rest[i]);
            if (!have) out[n++] = rest[i];
        }
        return n;
    }
    return ult_wmodel_preload6(owner, out);
}

u32 ult_wmodel_preload6(const char *owner, const char *out[6])
{
    u32 n = 0;
    {
        const char *f[2];
        u32 nf = ult_wmodel_follow(owner, f);
        for (u32 i = 0; i < nf && n < 6; i++) out[n++] = f[i];
    }
    for (u32 i = 0; i < sizeof kModels / sizeof *kModels && n < 6; i++)
        if (!strcmp(kModels[i].owner, owner)) {
            bool have = false;
            for (u32 k = 0; k < n; k++) have = have || !strcmp(out[k], kModels[i].art);
            if (!have) out[n++] = kModels[i].art;
        }
    for (u32 i = 0; i < sizeof kHeld / sizeof *kHeld && n < 6; i++) {   // (every held article once: Inkling's three smash weapons)
        if (strcmp(kHeld[i].owner, owner)) continue;
        bool have = false;
        for (u32 k = 0; k < n; k++) have = have || !strcmp(out[k], kHeld[i].h.article);
        if (!have) out[n++] = kHeld[i].h.article;
    }
    return n;
}

// Worn articles (claim ult.mario.fludd-model, tier 2 for the joint, tier 4 for the motions): F.L.U.D.D.'s pump rests in Mario's model space with its Have joint
// on his Hip's rest place (0 5.49 0; the tank behind, z -2.6 .. -4); the game's trace puts the pump's own place at his hip joint less that offset
// (pbmb_fx 441 .. 547: 0.4 - 0.5 above his feet, moving with the hip). lua2cpp_mario SPECIAL_LW / _CHARGE / _SHOOT change its motion with his
// (start, hold, light / heavy) and park it in WAIT ("wait") between.
bool ult_wmodel_worn(s32 kind, UltWmodelWorn *out)
{
    if (kind != ULT_WK_MARIO_PUMP) return false;
    *out = (UltWmodelWorn){ "pump", "hip", "have", false, false };
    return true;
}

u64 ult_wmodel_worn_motion(s32 kind, u64 owner_kind)
{
    if (kind != ULT_WK_MARIO_PUMP) return 0;
    static const char *const kMap[][3] = {
        { "special_lw_start", "special_air_lw_start", "start" }, { "special_lw_hold", "special_air_lw_hold", "hold" },
        { "special_lw_light", "special_air_lw_light", "light" }, { "special_lw_heavy", "special_air_lw_heavy", "heavy" },
    };
    for (u32 i = 0; i < sizeof kMap / sizeof *kMap; i++)
        if (owner_kind == ult_hash40(kMap[i][0]) || owner_kind == ult_hash40(kMap[i][1])) return ult_hash40(kMap[i][2]);
    return ult_hash40("wait");
}

// The game script of fighter `e`'s current motion (NULL none).
static const Script *motion_game_script(const World *w, const Entity *e)
{
    const UltChar *c = e && e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE ? ult_char(w, e) : NULL;
    const UltExt *x = c ? ult_cext(e) : NULL;
    if (!x || x->motion < 0 || (u32)x->motion >= c->nmotions || !c->motions[x->motion].game) return NULL;
    return world_script(w, c->motions[x->motion].game);
}

// (Pyra's and Mythra's attacks open the Aegis's blade by add_motion_partial in sub-scripts: 12 + 18 calls that 58 moves call; ult_script_scan.h)
bool ult_wmodel_script_partial(const World *w, const Entity *e, f32 frame, u64 *kind, f32 *rate, f32 *at)
{
    static u32 crc;
    if (!crc) crc = ult_crc32("ArticleModule::add_motion_partial", strlen("ArticleModule::add_motion_partial"));
    const Script *sc = motion_game_script(w, e);
    return sc && ult_scan_partial(sc->words, sc->nwords, frame, crc, kind, rate, at);
}

// PB-U-MODELS (claim ult.model.script-articles): the owner's articles its motion's game script makes (ArticleModule::generate_article(id, linked) up to the
// current frame, not yet removed) that the sim has no weapon for. The sim makes nothing for them (no def: the interpreter has no status code to run), so
// no entity is there to draw; the script's own calls are the record. 96 (fighter, article) pairs of 118 the scenarios ask for and the sim never makes
// have a model folder (tools/ult/ultmodelcensus.py). Drawn from fighter/<owner>/model/<article> by the frontend (ult_draw_script_wmodel), unless listed here.
// The id's name is the lua constant FIGHTER_<OWNER>_GENERATE_ARTICLE_<NAME>, the folder its lower case (checked against the archive's folders: 96 of 96).
// Not drawn by the rule (why):
static const struct { const char *name, *why; } kScriptSkip[] = {
    { "arwing", "Final Smash vehicle, world-placed" },       { "wolfen", "Final Smash vehicle, world-placed" },     { "gunship", "Final Smash vehicle, world-placed" },
    { "entry", "entrance prop, world-placed" },              { "dokan", "entrance pipe, world-placed" },            { "bigpacman", "Final Smash, world-placed" },
    { "monsterball", "an item's model, not the fighter's" }, { "warpstar", "world-placed vehicle" },                { "stone", "replaces the fighter's body" },
    { "shrine", "Final Smash, world-placed" },               { "rescue", "recovery prop, world-placed" },           { "parachute", "recovery prop, world-placed" },
    { "gate", "world-placed" },                                                        { "tico", "the Luma: its own entity in the game" },
    { "mona", "Final Smash, world-placed" },                 { "transportation", "Final Smash, world-placed" },     { "squid", "the sim's own article" },
    { "hookshot", "a chain between hand and target: world-placed" }, { "himohebi", "a rope between hands: world-placed" }, { "vine", "a whip to a target: world-placed" },
    { "fishingrod", "Steve's tool object (ult_pickel_obj.c)" }, { "pushobject", "Steve's object (ult_pickel_obj.c)" }, { "wing", "Steve's elytra, replaces a body mesh" },
    { "backpack", "swaps with the belly mesh by the owner's visibility" },
    { "cappy", "costume piece" },
    { "windummy", "a victory pose's stand-in, the fighter's own body (models.c ult_bake_props draws it on the select screen)" },
};

static bool agent_exists(const char *owner, const char *art)
{
    static struct { const char *agent; } s_all[512];
    static u32 s_n = 0xFFFFFFFFu;
    if (s_n == 0xFFFFFFFFu) {
        s_n = 0;
        for (s32 kk = 0; kk < 2048 && s_n < 512; kk++)
            if ((s_all[s_n].agent = ult_article_kind_agent(kk < 1024 ? kk : 0x20000 + (kk - 1024))) != NULL) s_n++;   // (the props' kinds carry the 0x20000 bit: PB-U-PROPS)
    }
    char want[64];
    snprintf(want, sizeof want, "%s_%s", owner, art);
    for (u32 i = 0; i < s_n; i++)
        if (!strcmp(s_all[i].agent, want)) return true;
    return false;
}

const char *ult_wmodel_script_skip(const char *owner, const char *art)
{
    for (u32 i = 0; i < sizeof kScriptSkip / sizeof *kScriptSkip; i++)
        if (!strcmp(kScriptSkip[i].name, art)) return kScriptSkip[i].why;
    // (Luigi's Poltergust has status code of its own (luigi_obakyumu) that the sim does not run: it makes no entity of it, so the rule draws it, in his grabs and
    // his air grab, from his model's space by his motion's name; PB-U-MODELS-A, claim ult.luigi.air-catch-scripts)
    if (agent_exists(owner, art) && !(!strcmp(owner, "luigi") && !strcmp(art, "obakyumu"))) return "the sim makes it (an entity, drawn from its own place)";
    if (held_or_follow(owner, art)) return "a held / follow row draws it";
    if (!strcmp(owner, "samus") || !strcmp(owner, "samusd")) {
        if (!strcmp(art, "gun") || !strcmp(art, "gbeam")) return "ult_draw_gbeam draws it";
    }
    if (!strcmp(owner, "luigi") && !strcmp(art, "plunger")) return "ult_draw_plunger draws it (models.c: its flight, the rope)";
    return NULL;
}

// (claim ult.model.script-held-unlinked) Ganondorf's sword (FIGHTER_GANON_GENERATE_ARTICLE_SWORD 1, fighter/ganon/model/sword: two joints, one 1-frame
// clip): game_attacks4 / _attackhi4 / _attacklw4 make it unlinked on frame 0 and lua2cpp_ganon has no status code for it, yet the game's frames show it in
// his right hand through the swing (sp_ganon_nrm_usmash_dsmash 470 .. 490, sp_ganon_nrm_dashatk_fsmash 548 .. 566). Its Have joint rides HaveR.
// Palutena's wings (FIGHTER_PALUTENA_GENERATE_ARTICLE_GODWING 0, fighter/palutena/model/godwing, root joint Attach): unlinked in game_attacks4 / _attacklw4,
// posed by the script's change_motion (claim ult.model.script-article-motion); their Attach joint rides her Bust (at her Trans they spread the wrong way
// in both smashes: sp_palutena_nrm_fsmash 444 .. 470, sp_palutena_nrm_dsmash 434 .. 465 match the game's frames on Bust).
static const struct { const char *owner, *article, *hand; } kScriptHand[] = {
    { "ganon", "sword", "haver" },
    { "palutena", "godwing", "bust" },
    // Diddy Kong's Rocketbarrels (FIGHTER_DIDDY_GENERATE_ARTICLE_BARRELJET 0, root joint Attach): game_win2 makes them unlinked on frame 0 and sets his body's
    // barrel set to barrel_invisible, so the article is the pack he flies in on; its win2 motion has no clip (fighter/diddy/motion/barreljet holds only its
    // motion list) and its WIN2 status does nothing, so at his Trans it stood on the floor while he fell (the playtest of 2026-12-28, diddykong 1, on the
    // select screen). On his Shaft joint (under Bust, at his back) it is where his body's own Barreljet mesh rides. Tier 3: claim ult.diddy.barreljet-win2
    { "diddy", "barreljet", "shaft" },
};

// PT1221 (claim ult.shizue.script-article-draw): Isabelle's script articles have no status code, and laid at her Trans by their motions (Simon's whip rule) or not drawn
// at all they were wrong in every move (the playtest of 2026-12-21, isabelle-fox 5 .. 8): their models say where they go. A model rooted on a Have joint is held:
// that joint on her hand (the jab's toy hammer, the forward tilt's umbrella, the side smash's party popper, the down smash's bucket, whose Have hangs under its
// Trans / Rot). The pompoms' model has two roots, HaveL and HaveR, the halves (meshes frontL / backL, frontR / backR): each on its hand (drawn at her Trans they
// stood at her feet). The up smash's stop sign (Trans / Rot / Trafficsign, its clip moves only up and down) stands on the floor ahead of her, face to the camera,
// in the world's axes: the game's sp_shizue_moves_fx frames show it about 6 ahead of her (read off the frame: 113 px at 19 px a unit), its face square on.
// PT1231b: the jab's hammer, the side smash's popper and the down smash's bucket are in her front hand (HaveL), as the game's frames show (on HaveR they were
// in her back hand: the playtest of 2026-12-31, isabelle-fox 2; sp_shizue_moves_fx 346, 660 .. 676, 848 .. 862); the umbrella stays on HaveR. The down tilt's
// weed (Have / Weeds) stands upright in the floor at her front hand, still through the move: on either hand by Have it lay sideways at her hips (isabelle-fox 3);
// its one clip (c02attacklw3) carries it about 4 forward over 583 .. 587 where the game's stays, so it is drawn in its rest pose, 5.5 ahead of her Hip (read off the frames).
// SM_ULT_SHIZUE_ARTS_OLD=1: as before.
static const UltWmodelScriptPlace kScriptPlace[] = {
    { "shizue", "picopicohammer", ULT_SP_HAND, "havel", "have", 0.0F },
    { "shizue", "umbrella", ULT_SP_HAND, "haver", "have", 0.0F },
    { "shizue", "cracker", ULT_SP_HAND, "havel", "have", 0.0F },
    { "shizue", "bucket", ULT_SP_HAND, "havel", "have", 0.0F },
    { "shizue", "weeds", ULT_SP_FLOOR_REST, NULL, NULL, 5.5F },
    { "shizue", "pompon", ULT_SP_TWO_HANDS, "haver", "haver", 0.0F },
    { "shizue", "trafficsign", ULT_SP_FLOOR, NULL, NULL, 6.0F },
};

bool ult_wmodel_script_place(const char *owner, const char *art, UltWmodelScriptPlace *out)
{
    if (SM_ENV_ONCE("SM_ULT_SHIZUE_ARTS_OLD")) return false;
    for (u32 i = 0; i < sizeof kScriptPlace / sizeof *kScriptPlace; i++)
        if (!strcmp(kScriptPlace[i].owner, owner) && !strcmp(kScriptPlace[i].article, art)) { *out = kScriptPlace[i]; return true; }
    return false;
}

const char *ult_wmodel_script_hand(const char *owner, const char *art)
{
    for (u32 i = 0; i < sizeof kScriptHand / sizeof *kScriptHand; i++)
        if (!strcmp(kScriptHand[i].owner, owner) && !strcmp(kScriptHand[i].article, art)) return kScriptHand[i].hand;
    return NULL;
}

// Kazooie in the held Breegull Blaster (PT1230b ULT-BANJO, the playtest of 2026-12-30 note 1; claim ult.buddy.blaster-partner-motion): from
// special_n_shoot_start (game_specialnstart makes FIGHTER_BUDDY_GENERATE_ARTICLE_PARTNER, fighter/buddy/model/partner) to frame 30 of
// special_n_shoot_end (game_specialnend removes it) Banjo's body shows no Kazooie: she is the partner article in his arms, and the C++ sets her
// motion from his. ref: main 13.0.2 FighterSpecializer_Buddy::update_special_n_partner_motion (main+0x895490), called by every SPECIAL_N_SHOOT
// status of lua2cpp_buddy: the upper-body partial's kind picks it first (special_n_shoot_upper_wait / _fire), else the motion's kind, by the
// tables below; the article's change_motion starts it from frame 0 on each change, so its frame is the frame of the motion that picked it.
// The two 32-character partial kinds and the main kinds not in Banjo's motion list are the tables' own (Kirby's copy shares the function).
// SM_ULT_BUDDY_NOPARTNER=1: as before (not drawn).
static u64 buddy_partner_kind(u64 k, bool partial)
{
    static const struct { u64 from; const char *to; } kPart[] = {
        { 0x1a5c0b8105ull, "special_n_wait" }, { 0x2011cd1176ull, "special_n_wait" }, { 0x1a793b0b2full, "special_n_fire" }, { 0x2034fd9b5cull, "special_n_fire" },
    }, kMain[] = {
        { 0x155fcf4b87ull, "special_n_start" }, { 0x19530b2052ull, "special_n_start" }, { 0x1b8831e5bfull, "special_n_start" }, { 0x1f27fa0b32ull, "special_n_start" },
        { 0x14719c269aull, "special_n_wait" },  { 0x1a82e0f07bull, "special_n_wait" },
        { 0x1454acacb0ull, "special_n_fire" },  { 0x1826dc417bull, "special_n_fire" },  { 0x1aa7d07a51ull, "special_n_fire" },  { 0x1e6625bbf8ull, "special_n_fire" },
        { 0x142c52b038ull, "special_n_turn" },  { 0x185e225df3ull, "special_n_turn" },  { 0x1adf2e66d9ull, "special_n_turn" },  { 0x1e1edba770ull, "special_n_turn" },
        { 0x14abc1a369ull, "special_n_jump" },  { 0x1a58bd7588ull, "special_n_jump" },
        { 0x14f7227a73ull, "special_n_fall" },  { 0x1a045eac92ull, "special_n_fall" },
        { 0x13c442747aull, "special_n_end" },   { 0x17b3c83abcull, "special_n_end" },   { 0x1901e5dd68ull, "special_n_end" },   { 0x1d9539df56ull, "special_n_end" },
        { 0x1effcaf365ull, "special_n_jump_aerial_f1" }, { 0x24ee9e0902ull, "special_n_jump_aerial_f1" },
        { 0x1de0b1705dull, NULL }, { 0x23b5404b86ull, NULL },   // (special_air_n_shoot_jump_fire: the partner's 0x13e5d8385c, its fire3 clip)
    };
    const u32 n = partial ? sizeof kPart / sizeof *kPart : sizeof kMain / sizeof *kMain;
    for (u32 i = 0; i < n; i++) {
        const u64 f = partial ? kPart[i].from : kMain[i].from;
        const char *t = partial ? kPart[i].to : kMain[i].to;
        if ((k & 0xFFFFFFFFFFull) == f) return t ? ult_hash40(t) : 0x13e5d8385cull;
    }
    return 0;
}

static u32 buddy_partner(const World *w, const Entity *e, UltWmodelScript *out, u32 n)
{
    if (SM_ENV_ONCE("SM_ULT_BUDDY_NOPARTNER") || n >= 4) return n;
    const UltExt *x = ult_cext(e);
    const UltMotionDef *pm = x->part_motion >= 0 && x->part_script != 3 ? ult_motion_def(w, e, x->part_motion) : NULL, *mm = ult_motion_def(w, e, x->motion);
    u64 k = pm ? buddy_partner_kind(pm->kind, true) : 0;
    f32 fr = x->part_frame;
    if (!k && mm) k = buddy_partner_kind(mm->kind, false), fr = x->frame;
    if (!k) return n;
    if (k == ult_hash40("special_n_end") && x->frame >= 30.0F) return n;   // (game_specialnend's remove_exist at 30)
    u32 i = 0;
    while (i < n && strcmp(out[i].article, "partner")) i++;
    if (i == n) memset(&out[n++], 0, sizeof *out), strcpy(out[i].article, "partner");
    out[i].linked = false, out[i].at = 0.0F;
    out[i].motion = k, out[i].motion_at = x->frame - fr;   // (the draw's frame: owner frame - motion_at)
    return n;
}

u32 ult_wmodel_script_articles(const World *w, const Entity *e, const char *owner, UltWmodelScript out[4])
{
    static u32 crc[4];
    if (!crc[0]) {
        static const char *const nm[4] = { "ArticleModule::generate_article", "ArticleModule::generate_article_enable", "ArticleModule::remove_exist", "ArticleModule::remove" };
        for (u32 i = 0; i < 4; i++) crc[i] = ult_crc32(nm[i], strlen(nm[i]));
    }
    if (SM_ENV_ONCE("SM_ULT_NOSCRIPTART") || ult_kirby_donor(w, e)) return 0;
    const Script *sc = motion_game_script(w, e);
    if (!sc && strcmp(owner, "luigi") && strcmp(owner, "buddy")) return 0;   // (Luigi's catch_pull has no script, yet his Poltergust stays: below; Kazooie's held Blaster too)
    UltScanArt s;
    memset(&s, 0, sizeof s);
    if (sc) ult_scan_articles(sc->words, sc->nwords, ult_cext(e)->frame, crc, &s, 8);
    char prefix[64];
    size_t pn = (size_t)snprintf(prefix, sizeof prefix, "FIGHTER_");
    for (const char *p = owner; *p && pn + 24 < sizeof prefix; p++) prefix[pn++] = *p >= 'a' && *p <= 'z' ? (char)(*p - 32) : *p;
    snprintf(prefix + pn, sizeof prefix - pn, "_GENERATE_ARTICLE_");
    u32 n = 0;
    for (u32 i = 0; i < s.n && n < 4; i++) {
        const char *cn = ult_lua_cname(prefix, (u32)s.id[i]);
        if (!cn) continue;
        const char *nm = cn + strlen(prefix);
        if (strlen(nm) >= sizeof out[n].article) continue;
        char lo[32];
        size_t j = 0;
        for (; nm[j]; j++) lo[j] = nm[j] >= 'A' && nm[j] <= 'Z' ? (char)(nm[j] + 32) : nm[j];
        lo[j] = 0;
        if (ult_wmodel_script_skip(owner, lo)) continue;
        memcpy(out[n].article, lo, j + 1);
        out[n].linked = s.linked[i] != 0, out[n].at = s.at[i];
        static u32 crc_mot;
        if (!crc_mot) crc_mot = ult_crc32("ArticleModule::change_motion", strlen("ArticleModule::change_motion"));
        out[n].motion = 0, out[n].motion_at = 0.0F;
        if (!ult_scan_article_motion(sc->words, sc->nwords, ult_cext(e)->frame, crc_mot, s.id[i], &out[n].motion, &out[n].motion_at)) out[n].motion = 0;
        n++;
    }
    // Luigi's Poltergust lives on past the grab's script that made it (game_catch*): CATCH_PULL's, CATCH_WAIT's, CATCH_ATTACK's, CATCH_CUT's and THROW's scripts only
    // change its motion (IS_EXIST_ARTICLE, change_motion), and only their status ends' other ways out remove it (lua2cpp_luigi CATCH_PULL end ...). Without this the rule
    // drew it in CATCH alone and he held Mario with no Poltergust on his back (sp_luigi_pt_grab_f 470 .. 560; claim ult.luigi.obakyumu-hold)
    if (!strcmp(owner, "luigi") && n < 4) {
        const s32 st = ult_cext(e)->status;
        bool have = false;
        for (u32 i = 0; i < n; i++) have = have || !strcmp(out[i].article, "obakyumu");
        if (!have && (st == UST_CATCH_PULL || st == UST_CATCH_DASH_PULL || st == UST_CATCH_WAIT || st == UST_CATCH_WAIT + 1 || st == UST_CATCH_WAIT + 2 || st == UST_THROW)) {
            static u32 crc_mot;
            if (!crc_mot) crc_mot = ult_crc32("ArticleModule::change_motion", strlen("ArticleModule::change_motion"));
            memset(&out[n], 0, sizeof out[n]);
            strcpy(out[n].article, "obakyumu");
            if (!sc || !ult_scan_article_motion(sc->words, sc->nwords, ult_cext(e)->frame, crc_mot, 2, &out[n].motion, &out[n].motion_at)) out[n].motion = 0;   // (FIGHTER_LUIGI_GENERATE_ARTICLE_OBAKYUMU 2)
            n++;
        }
    }
    if (!strcmp(owner, "buddy")) n = buddy_partner(w, e, out, n);
    return n;
}

// (claim ult.vfx.optional-hit-effect: the hit asks the effect besides its set, at the same place, unturned, size 1; Pyra's forward smash's
// EFLAME_ATTACK_S4S_EXPLOSION, sp_eflame_nrm_fsmash 476. 38 calls over Ken (18), Pyra (15), Diddy Kong (3) and Zelda (2).)
u64 ult_wmodel_optional_hit_effect(const World *w, const Entity *atk, s32 id)
{
    static u32 crc_set, crc_atk;
    if (!crc_set) crc_set = ult_crc32("AttackModule::set_optional_hit_effect", strlen("AttackModule::set_optional_hit_effect")),
                  crc_atk = ult_crc32("macros::ATTACK", strlen("macros::ATTACK"));
    const Script *sc = motion_game_script(w, atk);
    return sc ? ult_scan_optional_hit(sc->words, sc->nwords, ult_cext(atk)->frame, crc_set, crc_atk, id) : 0;
}

// The Aegis in its owner's hand (claims ult.eflame.esword-model, ult.eflame.esword-open): the blade opens with the script's to_open (10 frames at the
// call's rate, then the 20-frame open loop) and shuts with to_close (then the close loop); a motion whose script asks neither shows it shut, but for
// the motion the fighter's INT_ESWORD_INHERIT_OPEN_MOTION_KIND names (the smash attacks' hold: the start's open carries into it).
static bool esword_pose(const World *w, const Entity *owner, u64 *kind, f32 *frame)
{
    const UltExt *x = ult_cext(owner);
    const UltChar *c = ult_char(w, owner);
    u64 pk = 0;
    f32 rate = 1.0F, at = 0.0F;
    const f32 len = 10.0F;   // (z00toopen / z00toclose: 10 frames; z00open / z00close loop over 20)
    if (ult_wmodel_script_partial(w, owner, x->frame, &pk, &rate, &at)) {
        const f32 r = rate > 0.0F ? rate : 1.0F, f = (x->frame - at) * r;
        const bool open = pk == ult_hash40("to_open");
        if (f < len) { *kind = pk, *frame = f < 0.0F ? 0.0F : f; return true; }
        *kind = ult_hash40(open ? "open" : "close"), *frame = (f - len) / r;
        return true;
    }
    u64 inherit = 0;
    const bool inh = c && x->motion >= 0 && (u32)x->motion < c->nmotions && ult_wk_get_int64(x, 0x100000C0u, &inherit) && inherit &&
                     inherit == c->motions[x->motion].kind;   // (FIGHTER_EFLAME / ELIGHT_INSTANCE_WORK_ID_INT_ESWORD_INHERIT_OPEN_MOTION_KIND)
    *kind = ult_hash40(inh ? "open" : "close"), *frame = x->frame;
    return true;
}

// PT1230b (claim ult.master.axe-air-hand): Aymr in Byleth's down air. Its attack_air_lw clip (fighter/master/motion/axe c05attackairlw) keeps the axe's HaveR at
// the model's origin for the whole move, where its down special's and down smash's clips carry HaveR in his model space (special_lw frame 0: (-1.33, 6.90, -6.46),
// his own HaveR's place to 0.01): the down air's axe is held, its HaveR on his. Laid out at his feet as the other clips, the axe hung under him whatever his arms
// did (the playtest of 2026-12-30, byleth-fox 2). SM_ULT_AXE_AIR_FEET=1: as before
static bool master_axe_in_hand(const Entity *e)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULT_AXE_AIR_FEET") != NULL;
    return !off && e->art.kind == ULT_WK_MASTER_AXE && ult_cart(e)->motion == ult_hash40("attack_air_lw");
}

bool ult_wmodel_worn_pose(const World *w, const Entity *owner, const Entity *art, u64 *kind, f32 *frame)
{
    if (!w || !owner || !art || owner->kind != SM_KIND_FIGHTER) return false;
    if (art->art.kind == ULT_WK_EFLAME_ESWORD || art->art.kind == ULT_WK_ELIGHT_ESWORD) return esword_pose(w, owner, kind, frame);
    if (linked_row(art) >= 0) { *kind = ult_cart(art)->motion, *frame = ult_cart(art)->frame; return true; }   // (its own motion: claim ult.model.link-turn)
    if (master_axe_in_hand(art)) { *kind = ult_cart(art)->motion, *frame = ult_cart(art)->frame; return true; }   // (claim ult.master.axe-air-hand)
    return false;
}

bool ult_wmodel_worn_now(const Entity *e, UltWmodelWorn *out)
{
    const s32 k = e->art.kind;
    if (master_axe_in_hand(e)) {   // (Aymr in Byleth's down air, claim ult.master.axe-air-hand)
        *out = (UltWmodelWorn){ "axe", "haver", "haver", false, false };   // (its HaveR as the clip poses it, turned half round about z, on his)
        return true;
    }
    // the Aegis while held (Pyra's in HAVE: thrown it flies as a model of its own at its place; Mythra's is always held, a Photon Edge clone's in the
    // clone's hand): its HaveR joint on the holder's HaveR (claim ult.eflame.esword-model)
    if ((k == ULT_WK_EFLAME_ESWORD && ult_cart(e)->status == ULT_WS_ESWORD_HAVE) || k == ULT_WK_ELIGHT_ESWORD) {
        *out = (UltWmodelWorn){ "esword", "haver", "haver", false, false };
        return true;
    }
    const s32 lr = linked_row(e);
    if (lr >= 0) {   // (a weapon on its owner's joint: claim ult.model.link-turn)
        const char *ag = ult_article_kind_agent(k), *us = ag ? strchr(ag, '_') : NULL;
        if (!us) return false;
        *out = (UltWmodelWorn){ us + 1, kLinked[lr].joint, kLinked[lr].attach, true, false };
        // Diddy's Popgun (claim ult.props.diddy-gun-turn): its Have rests a quarter turn about the hand's side axis; with that turn taken off, the barrel stood
        // upright through the charge (the playtest of 2026-12-05, match 144720 note 3), where the game holds it level along the forearm with the grip in the
        // palm (sp_diddy_n_charge 400)
        if (k == ULT_WK_DIDDY_GUN && !SM_ENV_ONCE("SM_ULT_GUN_RESTTURN")) out->place_only = true;
        // Isabelle's rod (claim ult.shizue.rod-model) likewise: with its Have's rest turn it pointed at the camera; without it it lies along the cast as the game's
        if (k == ULT_WK_SHIZUE_FISHINGROD && !SM_ENV_ONCE("SM_ULT_ROD_RESTTURN")) out->place_only = true;
        return true;
    }
    // Simon's / Richter's axe in the hand (PT1221, simon 1): game_specialn makes the axe on frame 0 and shoots it on 30; until then it is HAVED, linked to the hand
    // (no lua sets its place: generate_article's C++), and nothing drew it, so the swing showed an empty hand where the game's raises the axe over his head
    // (sp_simon_art 345 .. 365). Its model's joints are Have and Axe: Have on his HaveR (claim ult.simon.axe-held-model).
    if ((k == ULT_WK_SIMON_AXE || k == ULT_WK_RICHTER_AXE) && ult_cart(e)->status == 0) {
        *out = (UltWmodelWorn){ "axe", "haver", "have", true, false };
        return true;
    }
    // PB-U-GLOW (claim ult.model.held-items): the items a special puts in the hand ride the owner's HaveR (the sims' fits: the holy water's place is
    // the joint's own, the Burst Grenade's 0.25 from it), their root on it, turned with the hand
    if (((k == ULT_WK_SIMON_HOLYWATER || k == ULT_WK_RICHTER_HOLYWATER || k == ULT_WK_SHEIK_BURSTGRENADE || k == ULT_WK_SNAKE_GRENADE_ITEM) && ult_cart(e)->status == 2) &&
        !SM_ENV_ONCE("SM_ULT_NOHELDITEM")) {   // (HAVED: 2 for all three)
        *out = (UltWmodelWorn){ ult_wmodel_model(NULL, k), "haver", k == ULT_WK_SNAKE_GRENADE_ITEM ? "have" : "trans", true, false };
        if (k == ULT_WK_SHEIK_BURSTGRENADE) out->attach = "have";
        return true;
    }
    // Peach's / Daisy's Vegetable in the hand (claim ult.peach.veg-hand): its Have on her HaveL (the joint the sim's place is), turned with the hand. Drawn at its place alone
    // it stood upright whatever the hand did (the player's peach note 2)
    if ((k == ULT_WK_PEACH_DAIKON || k == ULT_WK_DAISY_DAIKON) && ult_cart(e)->status == ULT_WS_BOMB_HOLD && !SM_ENV_ONCE("SM_ULT_VEG_PLACE")) {
        *out = (UltWmodelWorn){ ult_wmodel_model(NULL, k), "havel", "have", true, false };
        return true;
    }
    if (k == ULT_WK_LINK_BOMB || k == ULT_WK_TOONLINK_BOMB || k == ULT_WK_YOUNGLINK_BOMB) {   // (a bomb in the hand: claim ult.link.bomb-model)
        if (ult_cart(e)->status != ULT_WS_BOMB_HOLD) return false;
        // (Link's on HaveL; Toon Link's and Young Link's on HaveR, the hand opposite the sword: on HaveL it hung beside the sword, sp_toonlink_bomb 350 .. 380 of
        // the game; claim ult.toonlink.bomb-hand)
        *out = (UltWmodelWorn){ ult_wmodel_model(NULL, k), k == ULT_WK_LINK_BOMB ? "havel" : "haver", "have", false, false };
        return true;
    }
    if (k == ULT_WK_LINK_BOOMERANG || k == ULT_WK_TOONLINK_BOOMERANG || k == ULT_WK_YOUNGLINK_BOOMERANG) {   // (in the hand before the throw and after the catch: claim ult.link.boomerang-spin)
        if (ult_cart(e)->status != ULT_WS_BOOM_HAVED) return false;
        *out = (UltWmodelWorn){ "boomerang", "havel", "have", false, false };   // (HaveL: the raised hand of the game's frames, pbne 466 .. 482; on HaveR it hides behind him)
        return true;
    }
    return ult_wmodel_worn(k, out);
}

bool ult_wmodel_master_prop_follow(const Entity *e)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULT_MASTER_PROPSTAY") != NULL;   // (the props drawn where the sim made them, as before)
    const s32 k = e->art.kind;
    return !off && (k == ULT_WK_MASTER_SWORD || k == ULT_WK_MASTER_BOW || k == ULT_WK_MASTER_BATON) && ult_cart(e)->status == 0;
}

// The swordflare script's calls over the frames walked: the last flare on / off and the fade's frame after the last on (ult_script_scan.h)
typedef struct { u32 crc_vis, crc_fade; f32 on_at, fade_at; bool on, fade; } MasterFlareScan;
static void master_flare_visit(void *user, const uint32_t *a, uint32_t na, float t)
{
    MasterFlareScan *f = user;
    if (a[1] == f->crc_vis && ult_scan_tag(a, na, 1) == ULT_ARG_HASH40 && ult_scan_val(a, na, 1) == ult_hash40("flare")) {
        const u64 v = ult_scan_val(a, na, 2);
        if (v == ult_hash40("flare_on")) f->on = true, f->fade = false, f->on_at = t;
        else if (v == ult_hash40("flare_off")) f->on = false, f->fade = false;
    } else if (a[1] == f->crc_fade && f->on) {
        f->fade = true, f->fade_at = t;
    }
}

// fade_out_flare's length is native code (unread): the scripts that turn the glow off after a fade put it 5 frames later (effect_specialhiend: fade 7, off 12;
// effect_win3: 125 / 127), taken here as a linear fade over 5 frames (tier 2)
#define MASTER_FLARE_FADE 5.0F
f32 ult_wmodel_master_flare(const World *w, const Entity *owner, u64 motion, f32 frame)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULT_MASTER_NOFLARE") != NULL;
    const UltChar *c = !off && owner && owner->kind == SM_KIND_FIGHTER && owner->game == SM_GAME_ULTIMATE ? ult_char(w, owner) : NULL;
    const ScriptId sid = c ? ult_article_effect_script(c, ult_hash40("master_swordflare"), motion) : 0;
    const Script *sc = sid ? world_script(w, sid) : NULL;
    if (!sc) return 0.0F;
    MasterFlareScan f = { ult_crc32("VisibilityModule::set_int64", strlen("VisibilityModule::set_int64")),
                          ult_crc32("WeaponSpecializer_MasterSwordflare::fade_out_flare", strlen("WeaponSpecializer_MasterSwordflare::fade_out_flare")), 0.0F, 0.0F, false, false };
    ult_script_scan(sc->words, sc->nwords, frame, master_flare_visit, &f);
    if (!f.on) return 0.0F;
    if (!f.fade) return 1.0F;
    const f32 k = 1.0F - (frame - f.fade_at) / MASTER_FLARE_FADE;
    return k <= 0.0F ? 0.0F : k > 1.0F ? 1.0F : k;
}

// Donkey Kong's max face (claim ult.dk.max-face; lua2cpp_donkey): SPECIAL_N_LOOP's main loop, at INT_SPECIAL_N_COUNT = max_charge_frame,
// asks set_face_motion_by_priority(FACIAL_SPECIAL, special_n_max_face) as it changes to SPECIAL_N_END (the stored punch); SPECIAL_N_ATTACK's
// main loop cancels it once the punch's script sets FLAG_CANCEL_FACE (frame 16 / 20) and its exit zeroes the count. So the face is on while the
// count is at its max, but for the punch past that flag. Not modelled: another facial of a higher priority (a hit's) over it.
u64 ult_wmodel_face(const World *w, const Entity *e)
{
    const UltChar *c = ult_char(w, e);
    if (!c || !c->base.name || strcmp(c->base.name, "donkey")) return 0;
    const UltExt *x = ult_cext(e);
    s32 count = 0;
    bool cancel = false;
    if (!ult_wk_get_int(x, 0x100000BEu, &count)) return 0;   // FIGHTER_DONKEY_INSTANCE_WORK_ID_INT_SPECIAL_N_COUNT
    if ((f32)count < ult_vl(w, e, "param_special_n", "max_charge_frame")) return 0;
    if (x->status == 0x1FC && ult_wk_get_flag(x, 0x2100000Eu, &cancel) && cancel) return 0;   // SPECIAL_N_ATTACK past FLAG_CANCEL_FACE
    return ult_hash40("special_n_max_face");
}

bool ult_wmodel_arrow_held(const Entity *e)
{
    s32 k = e->art.kind;
    return (k == ULT_WK_LINK_BOWARROW || k == ULT_WK_TOONLINK_BOWARROW || k == ULT_WK_YOUNGLINK_BOWARROW) && ult_cart(e)->status == ULT_WS_ARROW_HOLD;
}
