// melee_ft_masterhand.h — Master Hand, the boss (melee_ft_masterhand.c, melee_ft_masterhand_item.c; research/melee/boss.md), and what
// it shares with Crazy Hand (melee_ft_crazyhand.c): the boss library (ftbosslib.c), the instance vars, the match's side of a boss fight.
#pragma once
#include "melee_game.h"
#include "melee_item.h"
#include "melee_specials.h"

// The state's motion vars (sm.vars) and the instance vars past the death timer; see MhI below
#define V(e, off) (*(s32 *)&(e)->sm.vars[(off)])
#define VF(e, off) (*(f32 *)&(e)->sm.vars[(off)])

enum { V_LASER_OFF = 24 };           // sm.vars: the four beams' item handles (+1), 16 bytes
// kMeleeFighters' index (the game's FighterKind is 27 / 28: melee_ft_row)
enum { MELEE_FT_MASTERHAND = 31, MELEE_FT_CRAZYHAND = 32 };
// the app's `--boss melee:hands`: not a fighter, a pseudo kind past kMeleeFighters (both hands: melee_boss_kinds)
enum { MELEE_BOSS_HANDS = 33 };

// The grab's callbacks (MeleeHit.cb_grab / cb_grabbed: the hand's side, the caught fighter's side) and the held fighter's common states
// (ftCo_MS_CaptureMasterHand .. ThrownMasterHand, ftmotionstates.c; Crazy Hand's CaptureCrazyHand .. ThrownCrazyHand after the Kirby /
// Yoshi / Leadead / Likelike / DownReflect states)
enum { MCB_MH_GRAB = 32, MCB_MH_CAPTURED = 33, MCB_CH_GRAB = 34, MCB_CH_CAPTURED = 35 };   // MCB_SPECIAL + 0 .. 3 (melee_hit.h)
enum { CO_MS_CAPTUREMH = 327, CO_MS_CAPTUREDAMAGEMH, CO_MS_CAPTUREWAITMH, CO_MS_THROWNMH };
enum { CO_MS_CAPTURECH = 336, CO_MS_CAPTUREDAMAGECH, CO_MS_CAPTUREWAITCH, CO_MS_THROWNCH };
const MeleeStateDef *melee_capturemh_state_def(s32 msid);
const MeleeStateDef *melee_capturech_state_def(s32 msid);

// ItemKind (ref: melee src/melee/it/forward.h)
enum { IT_MH_LASER = 125, IT_MH_BULLET = 126, IT_CH_LASER = 127, IT_CH_BULLET = 128, IT_CH_BOMB = 129 };

// The fighter rows (melee_specials.c) and their articles (ftMh_Init_OnLoad: x48_items[0] the laser, [1] the bullet; ftCh_Init_OnLoad: the
// laser, the bullet, the bomb)
extern const MeleeSpecials kMeleeSpecialsMasterHand, kMeleeSpecialsCrazyHand;
extern const MeleeItemDef kMeleeMhLaser, kMeleeMhBullet, kMeleeChBomb;

// ref: ftmasterhandfingerbeam.c:ftMh_MS_362_80152E28 (the four beams and their sounds) / ftMh_MS_362_80152F80 (they end); Crazy Hand's
// ftcrazyhandpoke.c:fn_80158534 / ftCh_Init_8015868C are the same, on the same four finger joints
void melee_mh_beams_spawn(World *w, Entity *e);
void melee_mh_beams_end(World *w, Entity *e);
// ref: itmasterhandbullet.c:it_802F0AE0 — a bullet from fighter part `part` plus `off`, the stronger (state 0) or the weaker (1)
void melee_mh_bullet(World *w, Entity *e, s32 part, Vec2 off, bool weak);
// ref: itcrazyhandbomb.c:it_802F0F6C — a bomb at joint `part`
void melee_ch_bomb(World *w, Entity *e, s32 part);
// ref: ft_084E.c:ft_80085134
void melee_mh_phys_transn(World *w, Entity *e);
// ftCo_800D4F24: the defeated hand leaves play
void melee_boss_gone(World *w, Entity *e);

// The boss's instance vars (Fighter.u.mh / u.ch x223C..x2258, and the state's motion vars Fighter.mv.mh / mv.ch) in Entity.sm.inst + 16 (48
// bytes; the layouts of ftMasterHand and ftCrazyHand agree there, both hands use this). Our own offsets: the decomp's overrun the 64 bytes.
typedef struct MhI {
    f32 timer;             // x223C: frames to the next attack
    Vec3 home;             // x2240: where Wait hangs
    s8 cat, role;          // x224C (the category), and what the scene asks of this hand (MhRole)
    s16 last, count, wait; // x2250 (the last attack), x2254 (since the last "force" attack), x2258
    s32 max_hp;            // the stamina (Player_SetOtherStamina)
    f32 dist;              // mv.x18: the distance left to the target
    s16 cb, ch_chr;        // mv.x4: what the hand does on arriving (the hand's own enum); the CharId of the hand the scene brings
    Vec3 tgt;              // mv.xC: the target
} MhI;
_Static_assert(sizeof(MhI) == 48, "MhI fills the instance vars past the death timer");
MhI *melee_boss_i(Entity *e);
// What the scene (gm_17C0.c:fn_8017C1A4) asks of a hand
enum MhRole {
    MH_ROLE_FIGHT,
    MH_ROLE_BRINGS_CH,   // Master Hand: Crazy Hand arrives when its stamina is down to half
    MH_ROLE_PARKED,      // Crazy Hand: in the match, out of play (invisible, untouchable, not stepped) until Master Hand brings it
};
// The boss entity's defeat ticks (sm.inst[0..8)): the tick its stamina ran out + 1 (0 while it fights), the tick it left play + 1
u32 *melee_boss_defeat(Entity *e);

// --- ftbosslib.c, shared by both hands (the sim's units; floor 0 of the stage) ---------------------------------------------------
// ref: ftbosslib.c:ftBossLib_8015C208 — the nearest opponent's point (the hand's own place when there is none)
Vec3 melee_boss_target(World *w, Entity *e);
// ref: mplib.c:mpFloorGetLeft / mpFloorGetRight (0, ...): x of the ends of the stage's floor 0
f32 melee_boss_floor_end(const World *w, bool right);
// ref: ftbosslib.c:ftBossLib_8015BE40 — head for tgt: the whole way if within `near`, else `dist * speed` along the line (*dist_out: 0 on arriving)
void melee_boss_chase(World *w, Entity *e, Vec3 tgt, f32 *dist_out, f32 near, f32 speed);
// ref: ftbosslib.c:ftBossLib_8015BF74 (add) / 8015C010 (set): x velocity towards the nearest opponent, at most `max`
void melee_boss_chase_x(World *w, Entity *e, f32 max, bool add);
// ref: ftbosslib.c:ftBossLib_8015C190 — keep x inside floor 0's ends
void melee_boss_clamp_floor(World *w, Entity *e);
// The hand of that kind (a live fighter, or the defeated hand parked out of play), NULL when the match has none
Entity *melee_boss_hand(World *w, s32 kind);
// ref: ftbosslib.c:ftBossLib_8015C2E0 / 8015C31C / 8015C358 / 8015C3A0 — the other hand's state: Master Hand's Damage / Damage2 (344 / 345),
// Crazy Hand's (385 / 386), and whether either is out of play
bool melee_boss_mh_down(World *w);
bool melee_boss_mh_gone(World *w);
bool melee_boss_ch_down(World *w);
bool melee_boss_ch_gone(World *w);
// ref: ftbosslib.c:ftBossLib_8015C5F8 — the hand's voice, one of four
void melee_boss_voice(World *w, Entity *e);
// A boss's full stamina by the difficulty (ftBossLib_8015C530: Master Hand's attributes, whichever hand is asked); 0 with no Master Hand data
s32 melee_boss_stamina(const World *w, s32 level);
// The defeat sequence's lengths (ftBossLib_8015C74C .. 8015C9CC: Master Hand's x164 / x168 / x16C / x170 / x174), -1 with no Master Hand data
s32 melee_boss_seq(const World *w, s32 which);

// The grab, both halves (ftMh_MS_388_80155A58 / ftCh fn_8015B548: the caught fighter pulled into the fist in common state `ms`; the held fighter's waiting
// states; ftCo_800DE2A8 + ftCo_800DE7C0: the hand lets it fly, in `thrown_ms`, the launch facing the other way when `flip`)
void melee_boss_caught(World *w, Entity *hand, Entity *victim, s32 ms);
void melee_boss_held_state(World *w, Entity *victim, s32 msid);
void melee_boss_let_fly(World *w, Entity *hand, s32 thrown_ms, bool flip);

// --- what the match and the frontend ask of the boss (boss.md §4) --------------------------------------------------------
// The boss's difficulty (ref: ftbosslib.c:ftBossLib_8015C530): `level` 0..5 picks the stamina from the attributes, `hp` > 0 sets it
void melee_boss_set_level(World *w, Entity *e, s32 level, s32 hp);
// Its remaining stamina (Player_GetRemainingHP) and its full amount; -1 with no boss in the match. With both hands: the sums
s32 melee_boss_hp(const World *w, s32 *max_hp);
// One hand's remaining stamina and its full amount (kind MELEE_FT_MASTERHAND / MELEE_FT_CRAZYHAND); -1 when that hand is not in the match
// (Crazy Hand before the scene has brought it)
s32 melee_boss_hand_hp(const World *w, s32 kind, s32 *max_hp);
// The fight's phase: 0 none, 1 fighting, 2 defeated (the sequence of fn_8017C1A4 case 7 playing), 3 over (the match may end)
enum { MELEE_BOSS_NONE, MELEE_BOSS_FIGHT, MELEE_BOSS_DEFEATED, MELEE_BOSS_OVER };
s32 melee_boss_phase(const World *w);
// Debug (the app's --boss-attack STATE): when the hand is waiting, start the attack of that state (one of the decomp's list: 347 349 351 354 355 358 359 362 365 367 370 371 379 380) now
void melee_boss_force(World *w, s32 state);

// The kinds of kMeleeFighters a `--boss` choice (MatchKey.boss, the kind + 1) needs loaded: both hands for MELEE_BOSS_HANDS (Master Hand
// first), the one hand otherwise; their count (0: none). Crazy Hand alone also loads Master Hand's data (its stamina table).
s32 melee_boss_kinds(s32 boss, s32 out[2]);
// A boss fight's spawn, after the players': `boss` (the kind + 1) at the stage's start places, port SM_MAX_PORTS - 1 (no player owns it;
// both hands share it: one team). chr[]: the CharIds of melee_boss_kinds' kinds. Returns the first hand in play (NULL: none could start).
Entity *melee_boss_start(World *w, s32 boss, const CharId chr[2], s32 level, s32 hp);
// One hand's spawn
Entity *melee_boss_spawn(World *w, CharId chr, s32 level, s32 hp);

// The bosses the app's `--boss melee:NAME` takes (the kind of kMeleeFighters, MELEE_BOSS_HANDS for both), terminated by a NULL name
static const struct { const char *name, *title; s32 kind; } kMeleeBosses[] = {
    { "masterhand", "Master Hand, Classic mode's boss", MELEE_FT_MASTERHAND },
    { "crazyhand", "Crazy Hand alone", MELEE_FT_CRAZYHAND },
    { "hands", "both hands: Crazy Hand joins when Master Hand is down to half", MELEE_BOSS_HANDS },
    { NULL, NULL, 0 },
};
