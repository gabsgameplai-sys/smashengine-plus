// au_label.h — a rough, shared label and element on every game sound (research/ui/audio_labels.md): the same vocabulary in
// all five games, so the presentation can tell a small hit from a big one, a voice line from a swing, fire from a punch.
//
// Presentation only. Nothing here changes what plays or how loud: the label rides on the voice (AuVoice.label, .element)
// for whoever wants to read it (the log, the audio inspector; later a voice-steal priority across games, the narrator's
// ducking). Nothing synced reads it; libm is fine.
//
// How a label is decided, first rule that answers:
//   1. the per-game override (data/audio_labels.toml: a sound's id or name -> label, element), the player's corrections;
//   2. what the adapter already knows for certain (its hint: the narrator, a footstep or landing command, the stage's own
//      schedule, a hit sound and its level);
//   3. what started the sound (its cause, read from the World when the event is spawned: au_cause_from_world): the owner
//      (fighter, projectile, item, stage), the fighter's action state mapped to a shared group by the game's own table
//      (AuLabelMap.group), this tick's contacts (hit, shield, clank) and knockback;
//   4. the sound's name in its game (Brawl's, Smash 4's and Ultimate's banks are named: "hit", "swing", "charge", "vc_"...);
//   5. its loudness (peak and RMS over the first 150 ms, times the level the adapter plays it at), which only splits a hit
//      of unknown strength into SMALL and BIG at the game's threshold (AuLabelMap.split_db);
//   6. OTHER.
// Element (a second axis): the hitbox's own element or sound attribute, mapped by the game's table (AuLabelMap.element);
// for a hit, the contact's hitbox (else the hit sound's type); for a swing, charge, shot or projectile, the move's first
// active hitbox (else the last one the same entity's same state had); voices, UI and the stage: NONE.
//
// $SM_AU_LABEL_LOG: each labelled voice start, one line ("1": stderr, else a file path appended to): game, sound id and
// name, label, element, how it was decided, the owner and state group, the measured level.
#pragma once
#include "au_mix.h"

typedef struct SimEvent SimEvent;

typedef enum AuLabel {
    AU_LABEL_NONE,            // unlabelled (not a game adapter's voice)
    AU_LABEL_OTHER,
    // contact
    AU_LABEL_HIT_SMALL, AU_LABEL_HIT_BIG, AU_LABEL_SHIELD_HIT, AU_LABEL_SHIELD_BREAK, AU_LABEL_CLANK, AU_LABEL_ITEM_HIT,
    AU_LABEL_EXPLOSION,
    // moves
    AU_LABEL_CHARGE, AU_LABEL_FIRE, AU_LABEL_SWING, AU_LABEL_PROJECTILE,
    // body
    AU_LABEL_STEP, AU_LABEL_LAND, AU_LABEL_JUMP, AU_LABEL_DODGE, AU_LABEL_LEDGE,
    // big moments
    AU_LABEL_KO, AU_LABEL_FINAL_SMASH, AU_LABEL_HIT_EXTRA,
    // voices
    AU_LABEL_VOICE, AU_LABEL_VOICE_ATTACK, AU_LABEL_VOICE_HURT, AU_LABEL_VOICE_KO, AU_LABEL_VOICE_TAUNT, AU_LABEL_NARRATOR,
    AU_LABEL_CROWD,
    // world
    AU_LABEL_STAGE, AU_LABEL_ITEM, AU_LABEL_UI,
    AU_LABEL_COUNT
} AuLabel;

typedef enum AuElement {
    AU_EL_NONE, AU_EL_PHYSICAL, AU_EL_SLASH, AU_EL_FIRE, AU_EL_ELECTRIC, AU_EL_ICE, AU_EL_WATER, AU_EL_MAGIC, AU_EL_WIND,
    AU_EL_GRASS, AU_EL_EXPLOSIVE, AU_EL_COUNT
} AuElement;

// What decided a label (the log's and the report's coverage)
typedef enum AuHow { AU_HOW_NONE, AU_HOW_OVERRIDE, AU_HOW_HINT, AU_HOW_CAUSE, AU_HOW_NAME, AU_HOW_LOUDNESS, AU_HOW_OTHER, AU_HOW_COUNT } AuHow;

// The shared groups a game's action states map to (AuLabelMap.group)
typedef enum AuGroup {
    AU_GRP_NONE, AU_GRP_MOVE, AU_GRP_JUMP, AU_GRP_LAND, AU_GRP_DODGE, AU_GRP_LEDGE, AU_GRP_GUARD, AU_GRP_GUARD_HIT,
    AU_GRP_SHIELD_BREAK, AU_GRP_ATTACK, AU_GRP_SMASH, AU_GRP_CHARGE, AU_GRP_SPECIAL, AU_GRP_THROW, AU_GRP_DAMAGE, AU_GRP_DEAD,
    AU_GRP_TAUNT, AU_GRP_ITEM, AU_GRP_FINAL, AU_GRP_ENTRY, AU_GRP_COUNT
} AuGroup;

// Who the sound's entity is
enum { AU_OWNER_NONE, AU_OWNER_FIGHTER, AU_OWNER_ARTICLE, AU_OWNER_ITEM, AU_OWNER_STAGE };

extern const char *const kAuLabelNames[AU_LABEL_COUNT];
extern const char *const kAuElementNames[AU_EL_COUNT];
extern const char *const kAuHowNames[AU_HOW_COUNT];
extern const char *const kAuGroupNames[AU_GRP_COUNT];
// "hit_big" -> AU_LABEL_HIT_BIG (also "big"/"small"/"voice" shorthands); -1 unknown
s32 au_label_parse(const char *s);
s32 au_element_parse(const char *s);
// The coarse grouping: fire, electric, ice, water, magic (darkness, PSI, aura), wind, grass; physical: normal, slash, explosive.
bool au_element_is_magic(u8 element);

// A hint an adapter gives beside the AuLabel values: a hit sound whose strength the event doesn't say.
#define AU_HINT_HIT 0xFE

// A game's tables. group: a fighter's action state (StateMachine.id as the game numbers it) -> AuGroup. element: a hitbox's
// element id and sound word (Hitbox.element, .sound, .game) -> AuElement, AU_EL_NONE when it can't tell. hit_element: the
// element of a hit sound by its type as the adapter's event gives it (Brawl's, Smash 4's and Ultimate's sound type; SSB64's and
// Melee's kind), AU_EL_NONE unknown. split_db: the level (dBFS, RMS over the first 150 ms x the play level) from which a hit
// of unknown strength is BIG. Any may be NULL.
typedef struct AuLabelMap {
    const char *game;         // the overrides' table and the log's name ("ssb64", "melee", "brawl", "sm4sh", "ultimate")
    u16 gid;                  // its GameId (SM_GAME_*): a hitbox of another game's entity isn't read with these tables
    u8 (*group)(s32 state);
    u8 (*element)(u32 el, u32 sound, u32 game_bits);
    u8 (*hit_element)(s32 type);
    f32 split_db;
} AuLabelMap;

// What the World said about the event's entity when it was spawned (au_cause_from_world), game-neutral.
typedef struct AuCauseRaw {
    u8 owner;                 // AU_OWNER_*
    u8 has_el, has_hit, young;// a hitbox element seen; a contact this tick; an article of the fighter spawned this tick or the last
    u8 contact;               // the contact's SM_HEV_* (HIT, SHIELD, CLANK...), 0xFF none
    s32 state, fstate;        // the entity's StateMachine.id; its fighter's (itself, or the article's owner), -1 none
    u32 frame, fframe;
    u32 el, el_sound, el_game;// the first active hitbox of the entity (else of its fighter): Hitbox.element, .sound, .game
    u32 hit_el, hit_sound, hit_game;   // the contact's hitbox
    u16 el_gid, hit_gid;      // the games of those hitboxes' entities
    s32 astate;               // the contact's attacker's fighter's StateMachine.id (a smash's hit is big), -1 none
    f32 kb, dmg;              // the contact's knockback (DAMAGE), its damage; -1 unknown
} AuCauseRaw;

// The entity's cause in w (post-step or mid-step); false when the entity isn't in w.
typedef struct World World;
bool au_cause_from_world(const World *w, const SimEvent *ev, AuCauseRaw *out);

// Where causes come from: the frontend's live World (au_label_set_world: read when the event is spawned, right after its step),
// or a tool's own lookup (the simulators' --wav-out render after the run, from the causes they kept as the events came: fn).
// NULL: none (labels from hints, names and loudness only).
void au_label_set_world(const World *w);
void au_label_set_source(bool (*fn)(void *user, const SimEvent *ev, AuCauseRaw *out), void *user);

// A sound's cause as the adapter keeps it from its spawn to its voice start (small: one per sound in flight).
typedef struct AuCause {
    u32 id;                   // the sound's id in its game (the overrides' key; the log's)
    const AuLabelMap *map;
    u8 hint;                  // an AuLabel the adapter is sure of, AU_HINT_HIT, or 0
    u8 owner, group, element, contact, flags;
    u8 agroup;                // the contact's attacker's group
    s8 level;                 // the hit's level as the event says it (0 = S ...), -1 unknown
    u8 nlevels;               // how many the game has (3: SSB64, Melee; 4: S, M, L, LL)
    u16 kb;                   // the contact's knockback, 0xFFFF unknown
    u16 fframe;
} AuCause;
enum { AU_CF_YOUNG = 1, AU_CF_CAUSE = 2, AU_CF_ART_YOUNG = 4 };

// The cause of an event (at its spawn). hint: an AuLabel, AU_HINT_HIT or 0; level / nlevels: the hit's (-1 / 0 none); hit_type:
// the hit sound's type for map->hit_element (-1 none).
void au_cause_take(AuCause *c, const AuLabelMap *map, const SimEvent *ev, u8 hint, u32 id, s32 level, u32 nlevels, s32 hit_type);
// A cause with nothing but a hint (the stage's schedule, a tool's render).
void au_cause_hint(AuCause *c, const AuLabelMap *map, u8 hint, u32 id);
// Decide the voice's label and element from its cause, its PCM and level (d->pcm, d->vol, d->bus) and its name (NULL none),
// and set d->label, d->element. Logs when $SM_AU_LABEL_LOG is set. Returns the label.
u8 au_label_apply(AuVoiceDesc *d, const AuCause *c, const char *name);

// The same decision for a tool's table (no voice): label, element and how; *level_db the measure (dBFS).
u8 au_label_decide(const AuCause *c, const AuPcm *pcm, f32 vol, AuBus bus, const char *name, u8 *element, u8 *how, f32 *level_db);

// The measure: RMS over the first 150 ms (dBFS, -100 silence) and the peak (0..1).
f32 au_label_measure(const AuPcm *pcm, f32 *peak);

// The overrides: data/audio_labels.toml ([<game>] tables of "<id or name>" = "<label>[,<element>]"). Read once on first use
// from data/audio_labels.toml under the working folder or $SM_DATA_DIR; au_label_load reads another file
// (NULL: forget them all). Returns the entries read, -1 when the file can't be read.
s32 au_label_load(const char *path);

// Counters since start (the inspector, tests): voices labelled per label and per how.
void au_label_counts(u32 by_label[AU_LABEL_COUNT], u32 by_how[AU_HOW_COUNT], u32 by_element[AU_EL_COUNT]);
