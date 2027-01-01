// ult_vfx_models.h — which Ultimate weapons are drawn as their own model, and how they are turned.
// Presentation only (library ultimatefx): nothing here reads or writes sim state beyond the entity on display.
//
// The weapons whose body is a model (the archive's fighter/<owner>/model/<article>/c0N: an arrow, a needle, a capsule, a boomerang, a
// missile) are drawn by the frontend's ult_draw_articles at the article's place; this table names the article folder per weapon kind
// (claim ult.model.article-models, tier 4: the archive's folders and the trace's weapon kind names), and the turn the model takes from
// the weapon's own speed (claim ult.vfx.weapon-aim, tier 4 for the arrows' model axis: read off the game's frames).
#pragma once
#include "sm_types.h"

struct Entity;
struct World;

// The model folder under fighter/<owner>/model/ of weapon kind `kind` (an ULT_WK_* value), NULL when that weapon is not a model
// (an effect: Fox's laser, Mario's fireball, Samus's charge shot) or not known yet. `owner` is the owner character's folder name.
const char *ult_wmodel_model(const char *owner, s32 kind);
const char *ult_wmodel_model_owner(s32 kind);   // that row's folder owner (NULL: no row)

// The fallback for the weapons ult_wmodel_model does not name (claim ult.model.agent-folder): the article part of the weapon's lua agent
// (rockman_crashbomb -> "crashbomb"), its owner part written to `owner`; NULL for a kind without a def or one the game shows as no model
// (ult_vfx_models.c kNotAgentModel). SM_ULT_NOAGENTMODEL=1 turns the rule off (comparisons).
const char *ult_wmodel_agent_model(s32 kind, char *owner, u32 nowner);
bool ult_wmodel_agent_drawn(s32 kind);   // the rule applies to `kind` (it has a def and is not listed)
// The prefix of the meshes a weapon model shows of its several figures and poses (the Wild Gunman: "Kurohuku_A" ...), NULL to show what its motion
// shows. SM_ULT_GUNMANALL=1: every figure (comparisons).
const char *ult_wmodel_vis_prefix(const struct Entity *e);
// The opacity a weapon model is drawn with (1: opaque): Photon Edge's clones are see-through. SM_ULT_GHOSTA=a overrides it (comparisons).
f32 ult_wmodel_ghost_alpha(const struct Entity *e);
// The model's +y laid along the facing (a weapon the game turns by its status code, not its motion: the Crash Bomber).
bool ult_wmodel_up_forward(s32 kind);
f32 ult_wmodel_world_axes(const struct Entity *e);   // >0: the model's axes are the world's, at that scale (the Leaf Shield)

// The turn of the weapon's model about the screen's axis (radians, counter-clockwise looking at the stage with the weapon flying toward +x):
// the angle of its speed for the weapons that point along their flight, 0 for the rest (spinning ones are turned by their motion).
f32 ult_wmodel_pitch(const struct Entity *e);

// True when the weapon's model points backward in the article's root frame (its head along the root's local +z, which runs back along the
// facing): the frontend turns it half a turn about the vertical.
bool ult_wmodel_flip(s32 kind);
bool ult_wmodel_owner_motion(s32 kind);
bool ult_wmodel_right_frame(s32 kind);     // (Dr. Mario's pill stack: the fighters' facing-right turn, either facing)
bool ult_wmodel_fighter_frame(s32 kind);   // (Toad, the Phantom: the fighters' turn facing right, its x mirror facing left)   // (Toad: drawn with his owner's motion kind)
// The size a weapon's model is drawn at, held and in flight (1: the model's own; claim ult.link.bomb-size)
f32 ult_wmodel_model_scale(s32 kind);
// A model standing nose up drawn nose along its facing and its face to the camera (the Lloid Rocket).
bool ult_wmodel_lay_front(s32 kind);

// The spin of a weapon model about its own x axis (radians; the model's x is the depth axis once placed, so the turn is in the screen's plane, its top
// toward the flight), at `t` world ticks (fractional: the draw's interpolation): Link's, Toon Link's and Young Link's boomerangs in flight (claim
// ult.link.boomerang-spin), 0 for the rest.
f32 ult_wmodel_spin(const struct World *w, const struct Entity *e, f32 t);

// A weapon the fighter holds while a status runs (the article is not in the sim: the bow, the blaster): its model folder under
// fighter/<owner>/model/, the owner's joint it is held on, and the article's own joint that sits on it (claim ult.model.held-articles).
typedef struct UltWmodelHeld {
    const char *article;   // "bow"
    const char *hand;      // the owner's joint ("havel")
    const char *attach;    // the article's joint placed on it ("have")
    bool by_kind;          // the article's motion is the one of the owner's motion's own kind (Mario's cape: special_s / special_air_s), not the one of its length
    bool link_rest;        // the attach joint sits on the hand at its rest place and its motion turns the article about the hand (the link rule of
                           // ult.model.link-turn: Inkling's brush swings by its Have track), not posed onto the hand (PB-E6-INK)
    bool model_space;      // not on the hand: the article's motion is laid out in the owner's model space, drawn at the owner's Trans (an article the
                           // script makes unlinked, generate_article(id, false): Inkling's smash weapons; claim ult.inkling.smash-articles)
} UltWmodelHeld;
// The weapons fighter `owner` holds in status `status` (UST_*; negative: in any): fills out[] (up to 2) and returns the count.
u32 ult_wmodel_held(const char *owner, s32 status, UltWmodelHeld out[2]);
// The same for a copying Kirby in the donor's special N: the donor's held weapons, *donor the folder's owner (0 when none; ult_vfx_models.c).
u32 ult_wmodel_held_kirby(const struct World *w, const struct Entity *e, const char **donor, UltWmodelHeld out[2]);
// True when a held article's game script has removed it by `frame` of its owner's motion (hash40 kind): Kirby's hammer at the end of the swing.
bool ult_wmodel_held_gone(const char *article, u64 motion_kind, f32 frame);
// The motion kind (hash40) held article `article` plays while its owner plays `owner_kind`, where it is told by name (K. Rool's Blunderbuss: his motion less
// special_n_ / special_air_n_); 0: the length rule (claim ult.krool.blunderbuss-model).
u64 ult_wmodel_held_motion(const char *article, u64 owner_kind);
// Fox's, Falco's and Wolf's blaster: the article motion its owner's neutral special has changed it to (open / loop / close) and that motion's frame; 0: none
u64 ult_wmodel_blaster_motion(const char *owner, u64 owner_kind, f32 owner_frame, f32 *frame);
// Inkling's squid form at her motion kind and frame: true while the squid shows (*squid_motion: the squid model's motion kind); *body_hidden while her body
// is hidden (claim ult.inkling.squid-form). Presentation only.
bool ult_wmodel_inkling_squid(u64 motion, f32 frame, bool *body_hidden, u64 *squid_motion);
// fighter/common/param/effect.prc's ink_effect_color by costume slot (the ink of Inkling's effects): ult_vfx.c hands its table over when it reads it; the
// fighters' ink overlay (models.c) reads it. False before that or without the table. Presentation only.
void ult_wmodel_set_ink_colours(const f32 (*rgb)[3], u32 n);
bool ult_wmodel_ink_colour(s32 costume, f32 out[3]);
// The held bow hidden by the owner's expression script at this motion and frame (Toon Link's and Young Link's start and end; claim
// ult.toonlink.bow-hand).
bool ult_wmodel_held_hidden(const char *owner, const char *article, u64 motion_kind, f32 frame);
// The ground motion kind a held article plays for its owner's air motion kind `kind` (Kirby's special_air_hi .. 4 -> special_hi .. 4: the air scripts ask
// the blade for the ground motions), `kind` itself for any other.
u64 ult_wmodel_ground_kind(u64 kind);

// An article the sim makes that rides on its owner's body (F.L.U.D.D. on Mario's back): drawn with the owner, its `attach` joint (as its motion
// poses it) on the owner's `joint`, not at the article's own place (claim ult.mario.fludd-model). False for every other kind.
typedef struct UltWmodelWorn {
    const char *article;   // the model folder under fighter/<owner>/model/ ("pump")
    const char *joint;     // the owner's joint ("hip")
    const char *attach;    // the article's joint placed on it ("have")
    bool rest;             // `attach` at its rest place, not as the motion poses it (a LinkModule link: the root rides the joint rigidly; claim ult.model.link-turn)
    bool place_only;       // with `rest`: only the rest place of `attach` is taken off, not its rest turn (the root keeps the joint's turn: Diddy's Popgun,
                           // claim ult.props.diddy-gun-turn)
} UltWmodelWorn;
bool ult_wmodel_worn(s32 kind, UltWmodelWorn *out);
// The same for an article as it is now: also a bomb while it is in its owner's hand (Link's, Toon Link's, Young Link's: the item's model,
// "item:<kind>", its Have joint on the owner's HaveL; claim ult.link.bomb-model).
bool ult_wmodel_worn_now(const struct Entity *e, UltWmodelWorn *out);
// PT1230b (claim ult.master.prop-follow): Byleth's Sword of the Creator, Failnaught's bow and the baton while they are linked to him (status 0): the game's
// records put each at his place every frame, playing its motion at his motion's frame; the sim leaves the props where they were made. True for such a prop.
bool ult_wmodel_master_prop_follow(const struct Entity *e);
// PT1230b (claim ult.master.sword-flare): the Sword of the Creator's glow, the swordflare weapon's model drawn over the sword in its pose (it has no motion of its
// own). Its effect script for the sword's motion shows it (VisibilityModule::set_int64 flare / flare2 on) from one frame and fades it
// (WeaponSpecializer_MasterSwordflare::fade_out_flare) from another: the glow's opacity at motion frame `frame`, 0 hidden. `owner`: the sword's owner.
f32 ult_wmodel_master_flare(const struct World *w, const struct Entity *owner, u64 motion, f32 frame);
// The motion kind (hash40 of its name) worn article `kind` plays while its owner plays motion kind `owner_kind` (both from the model's motion
// lists: the owner's status code changes the article's motion with its own, ArticleModule::change_motion), 0 for none.
u64 ult_wmodel_worn_motion(s32 kind, u64 owner_kind);
// A worn article whose motion is not its owner's motion's: the motion kind and frame it is posed at now (Pyra's and Mythra's Aegis, open or shut by
// the owner's game script: claim ult.eflame.esword-open). False: use ult_wmodel_worn_motion at the owner's frame.
bool ult_wmodel_worn_pose(const struct World *w, const struct Entity *owner, const struct Entity *art, u64 *kind, f32 *frame);
// The last ArticleModule::add_motion_partial the owner's current motion's game script asks at or before script frame `frame`: the partial motion
// kind, its rate and the frame it was asked at (false: none by then).
bool ult_wmodel_script_partial(const struct World *w, const struct Entity *e, f32 frame, u64 *kind, f32 *rate, f32 *at);
// The owner's script articles (claim ult.model.script-articles, PB-U-MODELS): the articles `owner`'s current motion's game script has made by its frame
// (ArticleModule::generate_article / _enable, not removed since) that the sim makes no weapon of: the model folder under fighter/<owner>/model/ (lower case
// of the FIGHTER_<OWNER>_GENERATE_ARTICLE_ constant), whether the call links it to the owner's model, the script frame it was made at. Fills out[] (up to 4).
// ult_wmodel_script_skip: why an article the script makes is not drawn by this rule (NULL: it is).
typedef struct UltWmodelScript {
    char article[32];
    bool linked;
    f32 at;
    u64 motion;      // the article's motion the script's last ArticleModule::change_motion names by the frame (0: none; claim ult.model.script-article-motion)
    f32 motion_at;   // the script frame of that call
} UltWmodelScript;
u32 ult_wmodel_script_articles(const struct World *w, const struct Entity *e, const char *owner, UltWmodelScript out[4]);
const char *ult_wmodel_script_skip(const char *owner, const char *art);
// A script article the game keeps on an owner's joint though the script makes it unlinked (generate_article(id, false)): the owner's joint its attach
// joint rides (NULL: none; claim ult.model.script-held-unlinked). Ganondorf's sword in his smash attacks (HaveR), Palutena's wings (Bust).
const char *ult_wmodel_script_hand(const char *owner, const char *art);
// Where a script article with its own placement rule goes (Isabelle's, claim ult.shizue.script-article-draw): on a hand by its attach joint, its two roots each on
// its hand (havel / haver, the meshes ending L / R), or on the floor dx ahead of the owner in the world's axes (ULT_SP_FLOOR_REST: there in its rest pose, its
// clip not played). False: the generic rules.
enum { ULT_SP_HAND, ULT_SP_TWO_HANDS, ULT_SP_FLOOR, ULT_SP_FLOOR_REST };
typedef struct UltWmodelScriptPlace { const char *owner, *article; int mode; const char *hand, *attach; float dx; } UltWmodelScriptPlace;
bool ult_wmodel_script_place(const char *owner, const char *art, UltWmodelScriptPlace *out);
// Isabelle's Lloid Trap: true for it, *top_only (READY: the head alone) and *sink (READY: burry_y down) (claim ult.shizue.lloid-draw).
bool ult_wmodel_lloid_trap(const struct World *w, const struct Entity *e, bool *top_only, float *sink);

// The effect (hash40) AttackModule::set_optional_hit_effect gave box `id` of fighter `atk`'s current attack (its game script up to its frame): a hit of the
// box asks it besides its hit set (claim ult.vfx.optional-hit-effect). 0 none.
u64 ult_wmodel_optional_hit_effect(const struct World *w, const struct Entity *atk, s32 id);

// Articles the sim does not make whose motion list carries the owner's own motion names and whose motions are laid out in the owner's model space
// (Simon's and Richter's whip, WEAPON_KIND_SIMON_WHIP 0x1AD / RICHTER_WHIP 0x1BE): drawn at the owner's Trans joint playing the motion of the owner's
// motion kind at the owner's frame, shown only while its list has that kind (claim ult.model.motion-follow-article). Fills out[] (up to 2) with the
// model folders under fighter/<owner>/model/ and returns the count.
u32 ult_wmodel_follow(const char *owner, const char *out[2]);
bool ult_wmodel_gbeam_window(u64 motion, f32 frame);   // (the grapple beam exists: its draw and its effect scripts)
bool ult_wmodel_gbeam_window_span(u64 motion, f32 pf, f32 cf);
bool ult_wmodel_follow_fx_only(const char *owner, const char *art);   // (no follow draw: its effect scripts and joints only; Samus's grapple beam)

// Effects on the joints of a motion-follow article: its effect script runs with its owner's motion (ult_vfx.c derive_follow_art, claim
// ult.vfx.follow-article-scripts) and its joints are posed by the frontend's model of it. The hook gives joint `joint` (hash40) of the owner's follow article
// `art` (the folder, "whip") posed on World `w` in world space (Mat43: the x, y, z axes and the place); false when it can't (no model yet), and the effect
// then rides the owner's HaveR joint. NULL (ultimatesim): always that fallback. Kept here (not in ult_vfx.c) so the frontend's tools link it alone.
struct World;
struct Mat43;
typedef bool (*UltVfxArtJointFn)(const struct World *w, const struct Entity *owner, const char *art, u64 joint, struct Mat43 *out);
void ult_vfx_set_art_joint_fn(UltVfxArtJointFn fn);
UltVfxArtJointFn ult_wmodel_art_joint_fn(void);

// Every article folder of `owner` the table can draw (flying weapons and held ones): the frontend asks for them when it first draws the owner, so
// the models are there when the weapon first shows (an import takes seconds). Fills out[] (up to 16: the agent rule's folders, up to 10, then
// the table's), returns the count. ult_wmodel_preload6: the table's only (up to 6).
u32 ult_wmodel_preload(const char *owner, const char *out[16]);
u32 ult_wmodel_preload6(const char *owner, const char *out[6]);

// True for an arrow still held (the nocked arrow of Link's bow): the frontend draws it with its owner, on the bow's string (ult_draw_held_wmodel),
// not at the weapon's own place (which is where it was made).
bool ult_wmodel_arrow_held(const struct Entity *e);

// The face motion (hash40 of its kind, 0 none) a fighter shows over its body motion (FighterUtil::set_face_motion_by_priority, which the sim
// does not keep): Donkey Kong's "special_n_max_face" from the Giant Punch's full charge until the punch lets it go (claim ult.dk.max-face).
u64 ult_wmodel_face(const struct World *w, const struct Entity *e);
