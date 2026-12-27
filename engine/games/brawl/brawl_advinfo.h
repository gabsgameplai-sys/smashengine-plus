// brawl_advinfo.h — the Subspace Emissary's enemy panel (the level interface's "zako" panel: the last enemy a player hit, its
// name, its card and its hit points as a red bar), read from the user's files for the PvE mode's HUD (app/hud_sse.c).
// Render-side only (library brawlrender); research/brawl/subspace.md §21, claims brawl.adv.zako-*.
//
// What the game draws (IfAdvZako in the DOL, driven by sora_adv_stage's stAdventureInfoEmZako; menu2/if_adv_mngr_en.pac's
// BRRES 1 holds the models):
//   InfAdvEnemy0000_TopN  the panel: under its enemyN node the card's frame (enemyBaseMat, the 16x16 AdvMenuEnemyBase1 corner
//                         mirrored into a rounded box) and the card (enemyMat, its AdvMenuEnemy.001 swapped for the enemy's own
//                         AdvMenuEnemy.NNN), both slanted parallelograms; pos00 is where the bar starts
//   InfAdvEnemy0001/0002  the bar of player 1 / 2: AdvMenuEnemyGage0 stretched from leftN to rightN, rightN.x set each frame to
//                         hp tan(rad(int(45 hp / max))) / 1.5 (IfAdvZako::dispZako 80108548; shown only while hp > 0)
//   InfAdvPos_TopN        the locator: the panel of player k sits at pos0(k+1); its CHR0 __0 frame 0 holds the 4:3 places,
//                         frame 1 the 16:9 ones (IfAdvZako::createLocator)
//   CHR0 / CLR0 InfAdvEnemy0000_TopN__1  the hit: enemyN shakes, the frame and card flash white (TEV konst 0), 10 frames
//   CHR0 / CLR0 InfAdvEnemy0000_TopN__0  the defeat: 31 frames of flashes, then enemyN flies off to the left as both fade
// The name is the enemy's message (menu/msg/adv_enemy_name_en.msbin, its index the enemy's value 23019) printed in black with a
// light grey edge at the panel's root (MuMsg, scale 1/16), the scene camera SCN0 "Info" / "InfoWide" (BRRES 11 / 12).
#pragma once
#include "rmodel.h"
#include "sm_types.h"

struct BrawlEnemyData;

#define BRAWL_ZAKO_HIT_FRAMES 10
#define BRAWL_ZAKO_DEATH_FRAMES 31
// One frame of a panel animation: enemyN's offset from its rest place (scene units), the frame's material colour (multiplied in),
// the card's TEV konst colour (added: the white flash; the frame's is the same, but in the defeat's first 10 frames, where it is a
// blue on the frame's white) and the card's alpha.
typedef struct BrawlZakoKey {
    f32 dx, dy;
    u8 mat[4];
    u8 konst[3];
    u8 card_a;
} BrawlZakoKey;

typedef struct BrawlZakoLayout {
    // the scene camera: its distance from the panels' plane and its vertical field of view (degrees)
    f32 cam_dist, cam_fovy;
    // the panel's origin for player 1 / 2: [0] 4:3, [1] 16:9 (scene units, y up)
    Vec2 loc[2][2];
    Vec2 enemy_n;              // enemyN's rest place from the panel's origin (the card group)
    Vec2 bar_at;               // pos00 from enemyN: the bar's left end
    f32 bar_h0, bar_h1;        // the bar's bottom and top from bar_at
    f32 bar_lead;              // the bar's left edge from bar_at at its middle height (it is slanted)
    Vec2 img0, img1;           // the panel image's (brawl_zako_panel_image) bottom-left and top-right from enemyN
    BrawlZakoKey hit[BRAWL_ZAKO_HIT_FRAMES], death[BRAWL_ZAKO_DEATH_FRAMES];
} BrawlZakoLayout;

// The panel's layout and animations from the user's files (brawl_fs). False when they aren't there.
bool brawl_zako_layout_load(BrawlZakoLayout *out);
// The frame and the enemy's card as the panel draws them at rest (both slanted, the card over the frame), rasterized from the
// panel's model with the card of enemy `kind`; `lit`: the same shape in white (the flash's overlay). The image spans the
// layout's img0..img1. False when the files aren't there (a kind without a card of its own keeps the panel's placeholder card).
bool brawl_zako_panel_image(s32 kind, bool lit, RmImage *out);
// The bar's texture (AdvMenuEnemyGage0).
bool brawl_zako_bar_image(RmImage *out);
// The enemy's name message index: its value 23019 (emValueAccesser::getConstantInt m41:22760 case 19, the header word 6 block's
// word 24; Enemy's init m41:3e50 stores it in LA-Basic 22, which the panel reads: m41:28764). -1 none.
s32 brawl_zako_name_id(const struct BrawlEnemyData *d);
// Message `id` of adv_enemy_name_en.msbin ("Primid"); false when absent.
bool brawl_zako_name(s32 id, char *out, size_t cap);
// The enemy kinds the panel never shows (stAdventureInfoEmZako m40:1693c skips a hit on these: the bosses and the like).
bool brawl_zako_kind_hidden(s32 kind);

// --- the bosses' gauge (research/brawl/tabuu.md §18; claims brawl.adv.boss-*) ----------------------------------------------
// What the game draws (IfAdvBoss in the DOL, driven by sora_adv_stage's stAdventureInfoEmBoss; menu2/if_adv_mngr_en.pac's BRRES 1):
//   InfAdvBoss0000_TopN  the panel: under bossiconN the icon's frame (bossbase, lambert42: the AdvMenuBossBase1 corner mirrored into a
//                        rounded box, its TEV konst colour added: a dark red edge at rest) and the boss's icon (icon, lambert40: the
//                        placeholder AdvMenuBoss.001 swapped for the boss's own AdvMenuBoss.NNN, the type-3 BRRES in its model archive);
//                        pos00 where the bar starts; textN0 / textR0 / textL0 the name's box
//   InfAdvBoss0001_TopN  the bar (boss 1; 0002 a second boss's): its rim (lambert44, AdvMenuBossBase2) and its red gauge (lambert39)
//                        both stretched from leftN to rightN; rightN.x = 50 hp / max each frame (IfAdvBoss::dispBoss 801092e0:
//                        linear, the tan the zako panel uses is computed and dropped), drawn only while hp > 0
//   InfAdvPos_TopN       the locator: boss 1 at pos06 (2 at pos08); its CHR0 __0 frames 2..9 (4:3) or 10..17 (16:9) are the panel's
//                        entry, one a frame from the first frame it is shown (IfAdvBoss::main), then it stays at the last
//   CHR0 / CLR0 InfAdvBoss0000_TopN__0  a hit (IfAdvMngr::setBossDamageDisp): 14 frames, bossiconN pulses and shakes, both konst
//                        colours flash red (ff0009) and back
//   CHR0 / CLR0 InfAdvBoss0000_TopN__1  the defeat (setBossDeathDisp): 60 frames, the frame and the icon fade out, then the panel goes
// The name is the boss's message (brawl_zako_name: the same value 23019) printed by MuMsg at the panel's root, black with a 221 grey
// edge, at scale 1/16. The scene camera is SCN0 "Info" (BRRES 11) at 4:3 and "InfoWide" (BRRES 12) at 16:9: 136.5 from the plane,
// 20 degrees, each with its own aspect.
#define BRAWL_BOSS_ENTRY_FRAMES 8
#define BRAWL_BOSS_HIT_FRAMES 14
#define BRAWL_BOSS_DEATH_FRAMES 60
#define BRAWL_BOSS_BAR_FULL 50.0F   // rightN.x at full hit points (IfAdvBoss::dispBoss: 50 hp / max)

// One frame of the panel's animation: bossiconN's offset from its rest place and its scale (the hit's shake and pulse), and the
// panel's alpha (the defeat's fade). The hit's colours are in the panel images (brawl_boss_panel_image's `frame`).
typedef struct BrawlBossKey {
    f32 dx, dy, sx, sy;
    u8 alpha;
} BrawlBossKey;

typedef struct BrawlBossLayout {
    f32 cam_dist, cam_fovy, cam_aspect[2];   // the scene cameras: [0] Info (4:3), [1] InfoWide (16:9)
    Vec2 at[2][BRAWL_BOSS_ENTRY_FRAMES];     // the panel's origin (pos06) over its entry: [0] 4:3, [1] 16:9 (scene units, y up)
    Vec2 icon_n;                              // bossiconN from the origin
    Vec2 img0, img1;                          // the panel image's bottom-left and top-right from bossiconN
    Vec2 bar_at;                              // pos00 from the origin: the bar's leftN
    f32 bar_y0, bar_y1;                       // the bar images' bottom and top from bar_at
    f32 cap_l, cap_r;                         // the bar's left end before leftN, its right end after rightN
    Vec2 text_at;                             // the name's box: its left end (textR0) and middle height (textN0), from the origin
    BrawlBossKey hit[BRAWL_BOSS_HIT_FRAMES], death[BRAWL_BOSS_DEATH_FRAMES];
} BrawlBossLayout;

// The gauge's layout and animations from the user's files (brawl_fs). False when they aren't there.
bool brawl_boss_layout_load(BrawlBossLayout *out);
// The icon in its frame, rasterized from the panel's model with boss `kind`'s own icon and the hit animation's konst colours at
// `frame` (0 at rest, 1..13 the hit's flash: BRAWL_BOSS_HIT_FRAMES), or BRAWL_BOSS_DEFEAT_LOOK: the defeat's (its animation leaves the
// konst colours to the materials' own: the frame's red edge goes, as the recording shows). It spans the layout's img0..img1. False
// when the files or the boss's icon aren't there.
#define BRAWL_BOSS_DEFEAT_LOOK BRAWL_BOSS_HIT_FRAMES
bool brawl_boss_panel_image(s32 kind, s32 frame, RmImage *out);
// The bar at full hit points cut in three: `piece` 0 its left end (cap_l wide), 1 the part between leftN and rightN (drawn stretched
// to the bar's length), 2 its right end (cap_r wide); each bar_y0..bar_y1 high.
bool brawl_boss_bar_image(s32 piece, RmImage *out);
// The kinds the game shows in this gauge (stAdventureInfoEmBoss: m40:15da0's list and its Galleom / hands cases): 46, 53..56, 58..60.
bool brawl_boss_kind_gauged(s32 kind);
