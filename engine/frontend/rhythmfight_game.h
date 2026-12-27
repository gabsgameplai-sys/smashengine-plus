// rhythmfight_game.h — what the rhythm fight's conductor (rhythmfight.c) needs to know about a game: one table per game (RfGameOps), one file
// per game (rf_melee.c, rf_ssb64.c, ...), one line per game in the registry (rf_games.c). research/ui/rhythm_fight.md §16 has the table's
// rules and the checklist for adding a game.
//
// The conductor itself is generic: it plans by rolling candidate pads out on the real engine (sim_save / sim_load, the hit log's contacts) and
// writes only pads, percents and positions. What differs per game is answered here: which states are free, when a new input can act, which
// states mean a KO, a tumble, a dodge; the parameter pack's lab-mode commits; the sound events; the units and the stage's size. Every distance
// in rhythmfight.c is in Melee units on Final Destination: a game's positions are read through `unit` (its GameModule.unit_scale: canonical
// units per game unit) and the stage-relative limits (the ledge margins, the reset points, the centre) through `stage_k` (the stage's main
// floor against Final Destination's), so Melee's numbers are its own (unit 1, stage_k 1: the Melee conductor is byte-identical to the one
// before this table).
//
// Presentation / testing code, local play only (rhythmfight.h).
#pragma once
#include "rhythmfight.h"

// Sound flags, the conductor's own (a game's sfx hook maps its event's flags onto them; Melee's MSFX_F_VOICE / MSFX_F_STEP have the same values)
enum { RF_SFX_F_VOICE = 4u, RF_SFX_F_STEP = 8u };

typedef struct RfGameOps {
    const char *name;        // "Melee" (logs, the studio)
    const char *id;          // "melee": the game's cache folder (<cache>/<id>/rhythmfight_sounds.txt, rfaudio.c) and gamedata's name
    u16 game;                // SM_GAME_* (Entity.game)
    u8 mgame;                // MGAME_* (the menus, the roster)
    const char *stage;       // the stage the fight plays on when the caller picks one (main.c find_stage's key: "fd", "dreamland")
    const char *stage_label; // ... its name ("Final Destination")
    const char *f1, *f2;     // the default pair (fighters.toml ids)
    u32 kinds;               // the RFK_* kinds the game can show (SSB64 has no spot dodge); the conductor's bag is cfg.kinds & this
    bool air_dodge;          // L in the air is an air dodge: the waveland down (an airborne fighter's way to the ground) and MV_WAVEDASH
    f32 unit;                // canonical units per game unit (GameModule.unit_scale: SSB64 1/30, the rest 1); 0: 1
    f32 stage_k;             // the stage-relative limits' scale (Final Destination's are 1); 0: measured at the start from the stage's main
                             // floor (its half-length against Final Destination's 85.6)
    f32 floor_y;             // (canonical) the stage's main floor height the "off the stage / still in the air" tests measure from
    u32 job_cap;             // a plan's search stops past this many rollout ticks (0: no limit): the best plan found so far, else the beat
                             // left without a contact. A game whose rollouts are slow (Ultimate's) keeps its worst plans short enough to make
                             // live; counted in rollout ticks, so the plans are the same however fast the machine is
    f32 sfx_slot_ms;         // the audio adapter's script clock: a sound's first voice starts up to this long after its tick's first frame
                             // (rfaudio.c's blob leads; Melee's melee_audio.c: 5 ms)
    // --- the fighter's state (each gets the fighter entity, never NULL) ---
    bool (*is_free)(const World *w, const Entity *e);      // free on the ground in a neutral state: Wait, a walk, a crouch (the match's start)
    bool (*can_act)(const World *w, const Entity *e);      // a new input this tick can start an action (out of hitlag)
    bool (*is_alive)(const Entity *e);                     // in play: not dead, not waiting to come back (a revival platform's drop counts)
    bool (*is_dead)(const Entity *e);                      // in a KO's death state
    bool (*is_tumble)(const Entity *e);                    // launched: the game's tumble (knockback past its threshold)
    bool (*is_rebirth_wait)(const Entity *e);              // on the revival platform, waiting (a stick down drops it)
    bool (*is_wait)(const Entity *e);                      // standing in Wait (the tests' standing-still count)
    // the dodge the live sim shows on a contact tick (the defender intangible, the attacker's hitbox out): RFK_SPOT or RFK_ROLL (`planned` is
    // the plan's kind, for an air dodge that is either)
    s32 (*dodge_seen)(const Entity *defender, s32 planned);
    // --- the match ---
    // the mode's rules and parameter pack as lab-mode commits on the live World (RfConfig.pack_params / pack_groups / pack_turbo / rules / air:
    // whatever of them the game has), at the first decision tick
    void (*apply_pack)(const RfConfig *cfg, World *w);
    u32 (*cancels)(void);                                  // act-out / Turbo cancels so far (statistics only; NULL: none)
    // a game sound event: its sound id and RF_SFX_F_* flags; false: not a game sound effect (a stop, the music, the announcer)
    bool (*sfx)(u32 kind, const u32 *args, u32 nargs, u32 *id, u32 *flags);
    // the fighter intangible as a whole (a dodge's), for a game whose HitBody.state / timed aren't the SM_HURT_* values (Brawl's are its own:
    // 0 normal, 1 invincible, 2 intangible); NULL: state or timed == SM_HURT_INTANGIBLE
    bool (*is_intangible)(const Entity *e);
} RfGameOps;

// The registry (rf_games.c): a game's table by SM_GAME_* / by MGAME_*; NULL when the rhythm fight doesn't play it.
const RfGameOps *rf_game_ops(u32 sm_game);
const RfGameOps *rf_game_ops_mgame(s32 mgame);
// The games it plays, in MGAME order (the studio's roster, the docs): `n` of them.
const RfGameOps *const *rf_game_list(u32 *n);

// Per-game tables (rf_<game>.c)
extern const RfGameOps rf_game_melee;
extern const RfGameOps rf_game_ssb64;
extern const RfGameOps rf_game_brawl;
extern const RfGameOps rf_game_sm4sh;
extern const RfGameOps rf_game_ultimate;

// The conductor's game (bound at the match's first decision tick from the fighters' Entity.game; Melee's until then).
const RfGameOps *rhythmfight_game(const RhythmFight *rf);
// A game sound event of the conductor's game: its id and RF_SFX_F_* flags (what rhythmfight_blob_pick / rhythmfight_snap_delay take).
bool rhythmfight_sfx(const RhythmFight *rf, u32 kind, const u32 *args, u32 nargs, u32 *id, u32 *flags);
