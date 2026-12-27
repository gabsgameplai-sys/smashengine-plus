// sndaudit — every fighter's moves against its sounds, headless (no speakers): for each fighter of each
// game the frontend offers, run each move the sim implements (from standing, by the pad) and compare the
// sound events it emits with the sound commands its scripts declare.
//
//   sndaudit [GAMEDATA_USAGE] [--games LIST] [--fighter KIND] [--costume N] [--moves LIST] [--md FILE]
//            [--wav DIR [--reel]] [--sounds FILE] [-v]
//   sndaudit [GAMEDATA_USAGE] --hosts [--games LIST] [--fighter ID] [--wav DIR] [-v]
//
// Per game (SSB64, Melee, Brawl, Smash 4, Ultimate), per fighter (the content's roster, `ok` ones): the
// fighter alone on its game's default stage, standing; then per move a restore of that snapshot and the
// move's pad script until the fighter stands again (or a cap). The moves: jab, the tilts, the smashes (stick and A, and on the
// C-stick), a dash attack, the aerials, the four specials, a grab, the shield, the taunts (SSB64 and Melee:
// D-pad up; the others up, side, down). What's recorded:
//   - performed: the move reached a motion (subaction, motion kind) the idle and jump baselines never
//     play; else "not performed" (the move isn't implemented for the fighter, or the pad didn't make it);
//   - declared: the sound commands in the scripts of the motions it reached (the sound thread and the
//     game script: SSB64's motion ops 14-20, Melee's 0x11/0x12/0x26/0x27/0x36/0x37, Brawl's 0A xx and
//     voice events in the sfx/main/other threads, Smash 4's and Ultimate's sound calls), and among them
//     the commands the game's emitter doesn't handle ("unhandled", by name);
//   - emitted: the sound events (plays) during the move, each resolved through the game's own audio
//     adapter as the fighter in its costume hears it: "unresolved" if no bank has it, and the bank a
//     voice came from (a costume's own bank where the game has one).
// Flags: SILENT (declared > 0, emitted 0), UNRESOLVED ids, UNHANDLED command names, NOT PERFORMED moves.
// --md writes the per-game summary (research/audio_audit.md's table). --wav renders each fighter's run
// (every move in turn) to DIR/<game>_<fighter>_c<costume>.wav through the same adapter and mixer the app
// uses (offline; nothing plays); with --reel, one file per game (DIR/<game>_reel[_<moves>].wav) instead. The
// costumes: --costume N, else 0 and, for the fighters with a costume's own banks, 1. Exit 0 unless a fighter
// failed to load.
// --sounds FILE appends a line "<game>\t<fighter id>\t<costume>\t<move>\t<voice 0/1>\t<sound>\t<bank>" for each sound play the
// run emits (the sound as the table above names it: Melee "sfx <id>", SSB64 "fgm <id>", the others the tone or entry;
// the bank where the game has one): tools/sounds/clippicker.py's list of what each fighter's moves play.
// --hosts: one fighter of each game (Mario) on every game's stage, each move's sounds against its own game's stage's (below, "--hosts";
// ctest xgame_sounds).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "au_mix.h"
#include "au_wav.h"
#include "brawl_audio.h"
#include "brawl_game.h"
#include "brawl_script.h"
#include "brawl_sound.h"
#include "brawl_status.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "melee_audio.h"
#include "melee_game.h"
#include "melee_script.h"
#include "melee_sound.h"
#undef ATTR
#include "sm4sh_audio.h"
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_script.h"
#include "sm4sh_sound.h"
#include "gen/sm4sh_acmd.h"
#include "ssb64_audio.h"
#include "ssb64_game.h"
#include "ssb64_script.h"
#include "ssb64_sound.h"
#undef ATTR
#include "ult_acmd.h"
#include "ult_audio.h"
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_sound.h"
#include "ult_status.h"
#include "sm_cache.h"

#define MAX_MOTIONS 48
#define MAX_UNRES 8

typedef enum { MV_GROUND, MV_AIR, MV_TAUNT } MoveClass;
typedef struct Move {
    const char *name;
    MoveClass cls;
    s32 ticks;
} Move;

// The moves, by pad (fwd: the fighter's facing). Per game: taunts as the game has them.
static const Move kMoves[] = {
    { "jab", MV_GROUND, 70 },        { "ftilt", MV_GROUND, 70 },      { "utilt", MV_GROUND, 70 },
    { "dtilt", MV_GROUND, 70 },      { "fsmash", MV_GROUND, 110 },    { "usmash", MV_GROUND, 110 },
    { "dsmash", MV_GROUND, 110 },    { "dash_attack", MV_GROUND, 90 },{ "nair", MV_AIR, 90 },
    { "fair", MV_AIR, 90 },          { "bair", MV_AIR, 90 },          { "uair", MV_AIR, 90 },
    { "dair", MV_AIR, 90 },          { "nspecial", MV_GROUND, 150 },  { "sspecial", MV_GROUND, 150 },
    { "uspecial", MV_GROUND, 170 },  { "dspecial", MV_GROUND, 150 },  { "grab", MV_GROUND, 80 },
    { "taunt_up", MV_TAUNT, 260 },   { "taunt_side", MV_TAUNT, 260 }, { "taunt_down", MV_TAUNT, 260 },
    { "fsmash_c", MV_GROUND, 110 },  { "usmash_c", MV_GROUND, 110 },  { "dsmash_c", MV_GROUND, 110 },
    { "shield", MV_GROUND, 70 },
    // movement (tools/sounds/clippicker.py's sound lists)
    { "walk", MV_GROUND, 60 },       { "dash", MV_GROUND, 60 },       { "jump", MV_GROUND, 90 },
    { "djump", MV_GROUND, 90 },
};
#define NMOVES ((s32)SM_ARRAY_COUNT(kMoves))

static s32 s_mgame;   // the game being audited
static bool s_verbose;
static FILE *s_voices;       // --sounds
static char s_voice_who[64]; // the fighter id and costume being audited

// --moves: a comma-separated list of move names or their prefixes ("taunt", "fsmash").
static bool move_wanted(const char *list, const char *name)
{
    for (const char *p = list; *p;) {
        const char *q = strchr(p, ',');
        size_t n = q ? (size_t)(q - p) : strlen(p);
        if (n && !strncmp(name, p, n)) return true;
        p += n + (q ? 1 : 0);
    }
    return false;
}

static bool has_move(s32 mgame, s32 m)
{
    const char *n = kMoves[m].name;
    if (mgame == MGAME_SSB64 && strstr(n, "_c")) return false;   // (no C-stick smashes: its C buttons jump)
    if (mgame == MGAME_SSB64 || mgame == MGAME_MELEE)   // one taunt (D-pad up in our GameCube mapping)
        return strcmp(n, "taunt_side") && strcmp(n, "taunt_down");
    return true;
}

static void move_pad(s32 mgame, s32 m, s32 u, s32 fwd, SmPad *p)
{
    memset(p, 0, sizeof *p);
    const char *n = kMoves[m].name;
    s8 f = (s8)(fwd > 0 ? 1 : -1);
    // a tilt: 40% of the stick's full tilt as each game reads the pad (SSB64 127, Ultimate 120, the GameCube
    // games and Smash 4 80)
    s32 tilt = (mgame == MGAME_SSB64 ? 127 : mgame == MGAME_ULTIMATE ? 120 : 80) * 2 / 5;
    if (mgame == MGAME_BRAWL && strstr(n, "tilt")) {   // (Brawl: as frontend_brawl --roster: most of the tilt, A held)
        if (!strcmp(n, "dtilt")) { if (u < 10) p->sy = (s8)(u < 3 ? -20 * (u + 1) : -70); if (u == 6) p->buttons = SM_PAD_A; }
        else if (u < 6) {   // a ramp (no flick: that would be a smash or a dash), A at 50% of the tilt
            s8 v = (s8)(u < 3 ? 13 * (u + 1) : 40);
            if (n[0] == 'f') p->sx = (s8)(v * f); else p->sy = v;
            if (u == 3) p->buttons = SM_PAD_A;
        }
        return;
    }
    if (!strcmp(n, "jab")) { if (u == 0) p->buttons = SM_PAD_A; }
    else if (!strcmp(n, "ftilt")) { if (u < 6) p->sx = (s8)(tilt * f); if (u == 0) p->buttons = SM_PAD_A; }
    else if (!strcmp(n, "utilt")) { if (u < 6) p->sy = (s8)tilt; if (u == 0) p->buttons = SM_PAD_A; }
    else if (!strcmp(n, "dtilt")) { if (u < 10) p->sy = (s8)-tilt; if (u == 0) p->buttons = SM_PAD_A; }
    else if (!strcmp(n, "fsmash")) { if (u < 3) p->sx = (s8)(127 * f); if (u == 0) p->buttons = SM_PAD_A; }
    else if (!strcmp(n, "usmash")) { if (u < 3) p->sy = 127; if (u == 0) p->buttons = SM_PAD_A; }
    else if (!strcmp(n, "dsmash")) { if (u < 3) p->sy = -127; if (u == 0) p->buttons = SM_PAD_A; }
    else if (!strcmp(n, "dash_attack")) { if (u < 14) p->sx = (s8)(127 * f); if (u == 12) p->buttons = SM_PAD_A; }
    else if (kMoves[m].cls == MV_AIR) {
        if (u < 3) p->buttons = mgame == MGAME_SSB64 ? SM_PAD_CU : SM_PAD_X;
        if (u == 9 || u == 10) {
            if (!strcmp(n, "fair")) p->sx = (s8)(90 * f);
            if (!strcmp(n, "bair")) p->sx = (s8)(-90 * f);
            if (!strcmp(n, "uair")) p->sy = 90;
            if (!strcmp(n, "dair")) p->sy = -90;
        }
        if (u == 10) p->buttons = SM_PAD_A;
    } else if (!strcmp(n, "nspecial")) { if (u == 0) p->buttons = SM_PAD_B; }
    else if (!strcmp(n, "sspecial")) { if (u < 3) p->sx = (s8)(110 * f); if (u == 1) p->buttons = SM_PAD_B; }
    else if (!strcmp(n, "uspecial")) { if (u < 3) p->sy = 110; if (u == 1) p->buttons = SM_PAD_B; }
    else if (!strcmp(n, "dspecial")) { if (u < 3) p->sy = -110; if (u == 1) p->buttons = SM_PAD_B; }
    else if (!strcmp(n, "grab")) { if (u < 2) p->buttons = SM_PAD_Z; }   // (SSB64 too: its GameCube layout, the default)
    else if (!strcmp(n, "shield")) { if (u < 40) p->buttons = SM_PAD_L, p->l = 255; }
    else if (!strcmp(n, "fsmash_c")) { if (u < 3) p->cx = (s8)(127 * f); }   // the C-stick
    else if (!strcmp(n, "usmash_c")) { if (u < 3) p->cy = 127; }
    else if (!strcmp(n, "dsmash_c")) { if (u < 3) p->cy = -127; }
    else if (!strcmp(n, "taunt_up")) { if (u < 2) p->buttons = SM_PAD_DU; }
    else if (!strcmp(n, "taunt_side")) { if (u < 2) p->buttons = fwd > 0 ? SM_PAD_DR : SM_PAD_DL; }
    else if (!strcmp(n, "taunt_down")) { if (u < 2) p->buttons = SM_PAD_DD; }
    else if (!strcmp(n, "walk")) { if (u < 40) p->sx = (s8)(tilt * f * 3 / 2); }
    else if (!strcmp(n, "dash")) { if (u < 30) p->sx = (s8)(127 * f); }
    else if (!strcmp(n, "jump")) { if (u < 3) p->buttons = mgame == MGAME_SSB64 ? SM_PAD_CU : SM_PAD_X; }
    else if (!strcmp(n, "djump")) { if (u < 3 || (u >= 25 && u < 28)) p->buttons = mgame == MGAME_SSB64 ? SM_PAD_CU : SM_PAD_X; }
}

// --- per game: the motion playing, the sound commands a motion's scripts declare, event resolution ----------

typedef struct Declared {
    u32 plays;                   // sound commands that play something
    u32 unhandled;               // of them, ones the game's emitter drops
    char unhandled_names[160];   // their names (first few)
} Declared;

static void note_unhandled(Declared *d, const char *name)
{
    d->unhandled++;
    if (strstr(d->unhandled_names, name)) return;
    size_t n = strlen(d->unhandled_names);
    if (n + strlen(name) + 2 < sizeof d->unhandled_names) snprintf(d->unhandled_names + n, sizeof d->unhandled_names - n, "%s%s", n ? "," : "", name);
}

static s32 motion_of(const World *w, const Entity *e)
{
    (void)w;
    switch (s_mgame) {
    case MGAME_SSB64: return ((const SSB64Ext *)e->game_ext)->motion_id;
    case MGAME_MELEE: return melee_cext(e)->anim_id;
    case MGAME_BRAWL: return brawl_cext(e)->motion;
    case MGAME_SM4SH: return sm4sh_cext(e)->motion;
    case MGAME_ULTIMATE: return ult_cext(e)->motion;
    default: return -1;
    }
}

static void walk(const Script *s, void (*fn)(const u32 *a, u32 n, Declared *d), Declared *d)
{
    for (u32 pc = 0; s && pc < s->nwords;) {
        u32 h = s->words[pc], op = SM_SCRIPT_OP(h), n = SM_SCRIPT_NARGS(h);
        if (op == SOP_GAME && pc + 1 + n <= s->nwords) fn(&s->words[pc + 1], n, d);
        pc += 1 + n;
    }
}

static void ssb64_op(const u32 *a, u32 n, Declared *d)
{
    if (n < 2 || a[0] != SSB64_SOP_SOUND) return;
    u32 op = a[1] >> 26;
    if (op >= 14 && op <= 20 && op != 16) d->plays++;
}

static void melee_op(const u32 *a, u32 n, Declared *d)
{
    if (n < 2 || a[0] != MELEE_SOP_COSMETIC) return;
    u32 op = a[1] >> 26;
    if (op == 0x11 || op == 0x12 || op == 0x26 || op == 0x27 || op == 0x36 || op == 0x37) d->plays++;
}

static void brawl_op(const u32 *a, u32 n, Declared *d)
{
    if (n < 2 || (a[0] != BRAWL_SOP_COSMETIC && a[0] != BRAWL_SOP_FIGHTER)) return;
    u32 code = a[1] >> 16;
    if (brawl_voice_list(code) >= 0) {
        d->plays++;
        return;
    }
    if (a[0] != BRAWL_SOP_COSMETIC || (code >> 8) != 0x0A || code == 0x0A03) return;
    d->plays++;
    switch (code) {
    case 0x0A00: case 0x0A01: case 0x0A02: case 0x0A05: case 0x0A07: case 0x0A09: case 0x0A0A: break;
    default: {
        char nm[16];
        snprintf(nm, sizeof nm, "%04X", code);
        note_unhandled(d, nm);
    }
    }
}

// Smash 4: the sound calls by name (gen/sm4sh_acmd.h), the handled ones sm4sh_sound.c's.
static const char *const kS4Handled[] = { "Sound_Effect", "Sound_Effect2", "Sound_Effect3", "Sound_Effect4", "Transient_Sound_Effect",
                                          "PLAY_SE_NO_3D", "PLAY_SE_REMAIN", "Low_Voice_Clip", "PLAY_FLY_VOICE", "PLAY_DAMAGESTOP",
                                          "PLAY_SEQUENCE_DAMAGESTOP", "unk_01A5A27C" };
static const char *const kS4Unhandled[] = { "EAT_SE", "ATTACK_SE", "DAMAGEFLY_SE", "DAMAGE_SE", "PLAY_LANDING_SE_REG", "REG_LANDING_SE" };

static const char *s4_name(u32 opcode)
{
    for (u32 i = 0; i < SM4SH_NACMD; i++)
        if (kSm4shAcmd[i].crc == opcode) return kSm4shAcmd[i].name;
    return NULL;
}

static void sm4sh_op(const u32 *a, u32 n, Declared *d)
{
    if (n < 2 || (a[0] != SM4SH_SOP_COSMETIC && a[0] != SM4SH_SOP_OTHER)) return;
    const char *nm = s4_name(a[1]);
    if (!nm) return;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kS4Handled); i++)
        if (!strcmp(nm, kS4Handled[i])) {
            d->plays++;
            return;
        }
    for (u32 i = 0; i < SM_ARRAY_COUNT(kS4Unhandled); i++)
        if (!strcmp(nm, kS4Unhandled[i])) {
            d->plays++;
            note_unhandled(d, nm);
            return;
        }
}

// Ultimate: the calls by the CRC-32 of "macros::NAME" (ult_acmd.h), the handled ones ult_sound.c's.
static const char *const kUltHandled[] = { "PLAY_SE", "PLAY_SE_NO_3D", "PLAY_SE_NO_3D_FORCE_AUTO_PITCH", "PLAY_SEQUENCE",
                                           "PLAY_SEQUENCE_DAMAGESTOP", "PLAY_STATUS", "PLAY_SE_REMAIN", "PLAY_LANDING_SE",
                                           "PLAY_DOWN_SE", "PLAY_STEP", "PLAY_STEP_FLIPPABLE", "PLAY_FLY_VOICE", "PLAY_DAMAGESTOP" };
static const char *const kUltUnhandled[] = { "SET_TAKEOUT_SE", "SET_TAKEOUT_SE_STATUS", "REG_LANDING_SE", "PLAY_SE_SET_HANDLE" };
static u32 s_ult_crc[SM_ARRAY_COUNT(kUltHandled) + SM_ARRAY_COUNT(kUltUnhandled)];

static u32 macro_crc(const char *name)
{
    char b[96];
    snprintf(b, sizeof b, "macros::%s", name);
    return ult_crc32(b, strlen(b));
}

static void ult_op(const u32 *a, u32 n, Declared *d)
{
    if (n < 2 || (a[0] != ULT_SOP_COSMETIC && a[0] != ULT_SOP_OTHER)) return;
    for (u32 i = 0; i < SM_ARRAY_COUNT(s_ult_crc); i++) {
        if (a[1] != s_ult_crc[i]) continue;
        d->plays++;
        if (i >= SM_ARRAY_COUNT(kUltHandled)) note_unhandled(d, kUltUnhandled[i - SM_ARRAY_COUNT(kUltHandled)]);
        return;
    }
}

static void declared(const World *w, const Entity *e, s32 motion, Declared *d)
{
    if (motion < 0) return;
    switch (s_mgame) {
    case MGAME_SSB64: {
        const SSB64Char *c = ssb64_char(w, e);
        if (motion < c->nmotions && c->scripts[motion]) walk(world_script(w, c->scripts[motion]), ssb64_op, d);
        break;
    }
    case MGAME_MELEE: {
        const MeleeChar *c = melee_char(w, e);
        if (motion < c->nactions && c->actions[motion].script) walk(world_script(w, c->actions[motion].script), melee_op, d);
        break;
    }
    case MGAME_BRAWL: {
        const BrawlChar *c = brawl_char(w, e);
        if ((u32)motion >= c->nsubs) break;
        const BrawlSub *s = &c->subs[motion];
        if (s->sfx) walk(world_script(w, s->sfx), brawl_op, d);
        if (s->main) walk(world_script(w, s->main), brawl_op, d);
        if (s->other) walk(world_script(w, s->other), brawl_op, d);
        break;
    }
    case MGAME_SM4SH: {
        const Sm4shMotionDef *m = sm4sh_motion_def(w, e, motion);
        if (m && m->sound) walk(world_script(w, m->sound), sm4sh_op, d);
        if (m && m->game) walk(world_script(w, m->game), sm4sh_op, d);
        break;
    }
    case MGAME_ULTIMATE: {
        const UltMotionDef *m = ult_motion_def(w, e, motion);
        if (m && m->sound) walk(world_script(w, m->sound), ult_op, d);
        if (m && m->game) walk(world_script(w, m->game), ult_op, d);
        break;
    }
    default: break;
    }
}

// The game's audio adapter for the run (and the WAV), and an event's resolution through it.
typedef struct Adapter {
    AuMixer mix;
    void *self;
    AuGame g;
    s32 kind, costume;           // the audited fighter
} Adapter;

static s32 s_who_kind[SM_MAX_ENTITIES], s_who_costume;
static bool who(void *u, s32 entity, s32 *kind, s32 *costume)
{
    (void)u;
    if (entity < 0 || entity >= SM_MAX_ENTITIES || s_who_kind[entity] < 0) return false;
    *kind = s_who_kind[entity];
    *costume = s_who_costume;
    return true;
}

static bool adapter_open(Adapter *ad, s32 mgame, const s32 *kinds, s32 nk, s32 costume)
{
    memset(ad, 0, sizeof *ad);
    au_mix_init(&ad->mix);
    ad->kind = kinds[0];
    ad->costume = costume;
    AuSetup st;
    memset(&st, 0, sizeof st);
    st.stage = -1;
    for (s32 i = 0; i < AU_SETUP_FIGHTERS; i++) st.fighter_kinds[i] = -1;
    for (s32 i = 0; i < nk && i < AU_SETUP_FIGHTERS; i++) {
        st.fighter_kinds[st.nfighters] = kinds[i];
        st.fighter_costumes[st.nfighters++] = costume;
    }
    st.who = who;
    switch (mgame) {
    case MGAME_SSB64: {
        Ssb64Audio *a = ssb64_audio_create(&ad->mix, &st);
        if (a) ad->self = a, ad->g = ssb64_audio_game(a);
        break;
    }
    case MGAME_MELEE: {
        MeleeAudioSetup ms;
        memset(&ms, 0, sizeof ms);
        for (s32 i = 0; i < 8; i++) ms.fighter_kinds[i] = -1;
        for (s32 i = 0; i < nk && i < 8; i++) ms.fighter_kinds[ms.nfighters++] = kinds[i];
        MeleeAudio *a = melee_audio_create(&ad->mix, &ms);
        if (a) ad->self = a, ad->g = melee_audio_game(a);
        break;
    }
    case MGAME_BRAWL: {
        BrawlAudio *a = brawl_audio_create(&ad->mix, &st);
        if (a) ad->self = a, ad->g = brawl_audio_game(a);
        break;
    }
    case MGAME_SM4SH: {
        Sm4shAudio *a = sm4sh_audio_create(&ad->mix, &st);
        if (a) ad->self = a, ad->g = sm4sh_audio_game(a);
        break;
    }
    case MGAME_ULTIMATE: {
        UltAudio *a = ult_audio_create(&ad->mix, &st);
        if (a) ad->self = a, ad->g = ult_audio_game(a);
        break;
    }
    default: break;
    }
    return ad->self != NULL;
}

static void adapter_close(Adapter *ad)
{
    if (ad->self && ad->g.destroy) ad->g.destroy(ad->self);
    ad->self = NULL;
}

// 0 not a sound, 1 a play, 2 a stop or another sound event.
static s32 classify(const SimEvent *ev)
{
    switch (s_mgame) {
    case MGAME_SSB64: return ev->kind == SSB64_EV_SFX ? 1 : ev->kind == SSB64_EV_SFX_STOP ? 2 : 0;
    case MGAME_MELEE: return ev->kind == MELEE_EV_SFX ? 1 : ev->kind == MELEE_EV_SFX_STOP ? 2 : 0;
    case MGAME_BRAWL:
        if (ev->kind == BRAWL_EV_SFX || ev->kind == BRAWL_EV_VOICE) return 1;
        if (ev->kind == BRAWL_EV_SFX_STOP || ev->kind == 0x0A03 || ev->kind == BRAWL_EV_HIT_SFX) return 2;
        if (brawl_voice_list(ev->kind) >= 0) return 1;
        return ev->kind >= 0x0A00 && ev->kind <= 0x0A0A ? 1 : 0;
    case MGAME_SM4SH: return ev->kind == S4_EV_SE ? 1 : ev->kind >= S4_EV_SE_STOP && ev->kind <= S4_EV_HIT_SE ? 2 : 0;
    case MGAME_ULTIMATE: return ev->kind == ULT_EV_SE ? 1 : ev->kind >= ULT_EV_SE_STOP && ev->kind <= ULT_EV_HIT_SE ? 2 : 0;
    default: return 0;
    }
}

// A play event's sound through the adapter: true if it names a sample. *name its name, *bank the bank
// it came from, *voice whether it's a voice. `silent_ok`: a sequence's pick of silence (not a failure).
static bool resolve(Adapter *ad, const SimEvent *ev, char *name, size_t nn, char *bank, size_t bn, bool *voice)
{
    name[0] = bank[0] = 0;
    *voice = false;
    const u32 *a = ev->args;
    switch (s_mgame) {
    case MGAME_SSB64: {
        Ssb64ScriptInfo si;
        u32 id = a[SSB64_SFX_ID] & 0xFFFF;
        snprintf(name, nn, "fgm %u", id);
        *voice = (a[SSB64_SFX_FLAGS] & SSB64_SFX_F_VOICE) != 0;
        return ssb64_audio_script_info(ad->self, (s32)id, &si);
    }
    case MGAME_MELEE: {
        s32 id = (s32)a[MSFX_ID];
        snprintf(name, nn, "sfx %d", (int)id);
        *voice = (a[MSFX_FLAGS] & MSFX_F_VOICE) != 0;
        if (a[MSFX_FLAGS] & MSFX_F_STEP) return true;   // the floor's material picks it
        return id == MELEE_SFX_NONE || id == MELEE_SFX_KEYOFF || melee_audio_has_sound(ad->self, id);
    }
    case MGAME_BRAWL: {
        s32 id = -1;
        if (ev->kind == BRAWL_EV_SFX) id = (s32)a[BSFX_ID];
        else if (ev->kind == BRAWL_EV_VOICE) id = brawl_audio_voice_event_id(ad->self, (s32)a[2], a[0], a[1], a[3]);
        else if (brawl_voice_list(ev->kind) >= 0) id = brawl_audio_voice_id(ad->self, ad->kind, (u32)brawl_voice_list(ev->kind), 0);
        else if (ev->nargs >= 4 && a[2] == 0) id = (s32)a[3];
        const char *nm = id >= 0 ? brawl_audio_sound_name(ad->self, id) : NULL;
        snprintf(name, nn, "%d %s", (int)id, nm ? nm : "?");
        *voice = nm && !strncmp(nm, "snd_vc_", 7);
        return id >= 0 && brawl_audio_sound_info(ad->self, id, NULL, NULL, NULL) > 0;
    }
    case MGAME_SM4SH: {
        u32 id = a[0];
        s32 kind = ev->nargs > 3 ? (s32)a[3] : ad->kind;
        u32 pick = id;
        if (id >> 31) {   // a sequence: every choice must resolve (silence is a choice)
            bool all = true, any = false;
            for (u32 r = 0; r < 64; r++) {
                u32 c = sm4sh_audio_seq_pick(ad->self, kind, id, r * 0x9E3779B9u);
                if (c == 0xFFFFFFFFu) continue;
                const char *tn = NULL, *bk = NULL;
                bool ok = sm4sh_audio_sound_for(ad->self, c, kind, ad->costume, &tn, &bk) != NULL;
                all &= ok;
                if (ok && !any) {
                    any = true, pick = c;
                    snprintf(name, nn, "seq %08X -> %s", id, tn);
                    snprintf(bank, bn, "%s", bk);
                }
            }
            if (!any) snprintf(name, nn, "seq %08X (silence or none)", id);
            *voice = strstr(bank, "snd_vc_") != NULL;
            return all && (any || sm4sh_audio_seq_pick(ad->self, kind, id, 0) == 0xFFFFFFFFu);
        }
        const char *tn = NULL, *bk = NULL;
        bool ok = sm4sh_audio_sound_for(ad->self, pick, kind, ad->costume, &tn, &bk) != NULL;
        if (ok) snprintf(name, nn, "%08X %s", id, tn);
        else {
            bool here = false;
            u32 bid = sm4sh_audio_bank_id(ad->self, pick, &here);
            snprintf(name, nn, "%08X ? bank %u%s %s", id, bid, bid == 0xFFFFFFFFu ? " (no row)" : here ? " (tone absent)" : " (not loaded)", tn ? tn : "");
        }
        snprintf(bank, bn, "%s", bk ? bk : "");
        *voice = strstr(bank, "snd_vc_") != NULL;
        return ok;
    }
    case MGAME_ULTIMATE: {
        u64 h = (u64)(a[USE_LABEL_HI] & 0xFF) << 32 | a[USE_LABEL];
        bool is_seq = false;
        u64 l = ult_audio_seq_pick(ad->self, h, 0, &is_seq);
        bool ok = true, any = false;
        if (is_seq) {
            for (u32 r = 0; r < 64; r++) {
                u64 c = ult_audio_seq_pick(ad->self, h, r * 0x9E3779B9u, NULL);
                if (!c) continue;
                const char *tn = NULL, *bk = NULL;
                bool k = ult_audio_label_for(ad->self, c, ad->kind, ad->costume, &tn, &bk) != NULL;
                ok &= k;
                if (k && !any) {
                    any = true;
                    snprintf(name, nn, "seq %010llx -> %s", (unsigned long long)h, tn);
                    snprintf(bank, bn, "%s", bk);
                }
            }
            if (!any) snprintf(name, nn, "seq %010llx (no choice names a sound)", (unsigned long long)h);
            // a choice whose label no bank has is the sequence's silence (ult_audio.h): only a sequence
            // none of whose choices plays is a failure
            ok = any;
        } else {
            const char *tn = NULL, *bk = NULL;
            ok = ult_audio_label_for(ad->self, l, ad->kind, ad->costume, &tn, &bk) != NULL;
            u32 fl = a[USE_FLAGS];
            snprintf(name, nn, "%010llx %s%s", (unsigned long long)h, ok ? tn : "?",
                     ok ? "" : fl & USE_F_LANDING ? " landing" : fl & USE_F_STEP ? " step" : fl & USE_F_STATUS ? " status" : fl & USE_F_GAME ? " game" : "");
            snprintf(bank, bn, "%s", bk ? bk : "");
        }
        *voice = strstr(bank, "fighter_voice/") != NULL;
        return ok;
    }
    default: return false;
    }
}

// --- the run ---------------------------------------------------------------------------------------------

typedef struct EvBuf {
    SimEvent ev[512];
    u32 n;
} EvBuf;
static EvBuf s_evs;
static void sink(void *u, const SimEvent *ev)
{
    (void)u;
    if (s_evs.n < SM_ARRAY_COUNT(s_evs.ev)) s_evs.ev[s_evs.n++] = *ev;
}

typedef struct MoveResult {
    bool performed;
    s32 nmot;
    s32 mot[MAX_MOTIONS];
    char states[160];
    Declared dec;
    u32 plays, voices, unresolved, silent_picks;
    char unres[MAX_UNRES][96];
    char voice_bank[128];
    char first[3][96];
    u32 nfirst;
} MoveResult;

typedef struct Totals {
    u32 fighters, moves, performed, silent, unresolved_moves, unresolved_ids, unhandled_moves, not_performed, wrong_bank;
    u32 taunts, taunts_performed, taunts_sound;
} Totals;

static bool in_set(const s32 *set, s32 n, s32 v)
{
    for (s32 i = 0; i < n; i++)
        if (set[i] == v) return true;
    return false;
}

static void add_set(s32 *set, s32 *n, s32 v)
{
    if (v >= 0 && !in_set(set, *n, v) && *n < MAX_MOTIONS) set[(*n)++] = v;
}

static const char *state_name(const World *w, const Entity *e, char *buf, size_t n)
{
    const StateDef *d = entity_state(w, e);
    const char *nm = d ? d->name : NULL;
    if (!nm && s_mgame == MGAME_SM4SH) nm = sm4sh_status_name(e->sm.id);
    if (!nm && s_mgame == MGAME_ULTIMATE) nm = ult_status_name(e->sm.id);
    if (!nm && s_mgame == MGAME_BRAWL) nm = brawl_status_name(e->sm.id);
    if (nm) snprintf(buf, n, "%s", nm);
    else snprintf(buf, n, "%d", (int)e->sm.id);
    return buf;
}

// WAV of a fighter's run: the adapter's mix, one tick at a time.
typedef struct Wav {
    f32 *buf;
    u32 frames, cap;
} Wav;
static bool s_reel;       // --reel
static Wav s_reel_wav;

static void wav_tick(Adapter *ad, Wav *wv, u64 tick)
{
    for (u32 i = 0; i < s_evs.n; i++) {
        if (!ad->g.want || !ad->g.want(ad->self, &s_evs.ev[i])) continue;
        FxInst fi;
        memset(&fi, 0, sizeof fi);
        fi.alive = fi.confirmed = fi.final = 1;
        fi.tick = tick;
        fi.ev = s_evs.ev[i];
        if (ad->g.spawn) ad->g.spawn(ad->self, &fi);
        if (ad->g.final) ad->g.final(ad->self, &fi);
    }
    const u32 per = AU_RATE / 60;
    if (wv && wv->buf) {
        if (wv->frames + per > wv->cap) {
            wv->cap = (wv->cap + per) * 2;
            wv->buf = realloc(wv->buf, (size_t)wv->cap * 2 * sizeof(f32));
        }
        au_mix_render(&ad->mix, wv->buf + 2 * (size_t)wv->frames, per);
        wv->frames += per;
    } else {
        static f32 scratch[AU_RATE / 60 * 2];
        au_mix_render(&ad->mix, scratch, per);
    }
}

static const char *game_key(s32 g);
static void run_move(Sim *sim, const u8 *snap, s32 m, s32 fwd, const s32 *base, s32 nbase, Adapter *ad, Wav *wv, u64 *tick,
                     MoveResult *r)
{
    memset(r, 0, sizeof *r);
    sim_load(sim, snap);
    s32 last_state = -99999, settled = 0;
    for (s32 u = 0; u < kMoves[m].ticks; u++) {
        SmPad p;
        move_pad(s_mgame, m, u, fwd, &p);
        s_evs.n = 0;
        sim_step_pads(sim, &p, 1);
        const World *w = &sim->world;
        const Entity *e = &w->entities[0];
        if (e->kind == SM_KIND_FIGHTER) {
            s32 mo = motion_of(w, e);
            if (!in_set(base, nbase, mo)) add_set(r->mot, &r->nmot, mo);
            // done: back in the baseline's motions on the ground for 20 ticks after the move
            settled = r->nmot && in_set(base, nbase, mo) && e->situation == SM_GROUND ? settled + 1 : 0;
            if (settled >= 20 && u >= 30) u = kMoves[m].ticks;   // (this tick's events still count)
            if (e->sm.id != last_state) {
                char nb[48];
                state_name(w, e, nb, sizeof nb);
                size_t n = strlen(r->states);
                if (n + strlen(nb) + 3 < sizeof r->states && !strstr(r->states, nb))
                    snprintf(r->states + n, sizeof r->states - n, "%s%s", n ? " " : "", nb);
                last_state = e->sm.id;
            }
        }
        for (u32 i = 0; i < s_evs.n; i++) {
            const SimEvent *ev = &s_evs.ev[i];
            if (classify(ev) != 1) continue;
            r->plays++;
            char nm[96], bk[128];
            bool voice;
            bool ok = resolve(ad, ev, nm, sizeof nm, bk, sizeof bk, &voice);
            if (s_voices && ok && !((s_mgame == MGAME_MELEE && (ev->args[MSFX_FLAGS] & MSFX_F_STEP)) || strstr(nm, "step") || strstr(nm, "landing")))
                fprintf(s_voices, "%s\t%s\t%s\t%d\t%s\t%s\n", game_key(s_mgame), s_voice_who, kMoves[m].name, voice ? 1 : 0, nm, bk);
            if (voice) {
                r->voices++;
                if (!r->voice_bank[0] && bk[0]) snprintf(r->voice_bank, sizeof r->voice_bank, "%s", bk);
            }
            if (r->nfirst < 3) snprintf(r->first[r->nfirst++], sizeof r->first[0], "%s", nm);
            if (!ok) {
                if (r->unresolved < MAX_UNRES) snprintf(r->unres[r->unresolved], sizeof r->unres[0], "%s", nm);
                r->unresolved++;
            }
        }
        wav_tick(ad, wv, (*tick)++);
    }
    r->performed = r->nmot > 0;
    for (s32 i = 0; i < r->nmot; i++) declared(&sim->world, &sim->world.entities[0], r->mot[i], &r->dec);
    // (a gap of silence between moves in the WAV)
    s_evs.n = 0;
    for (s32 i = 0; wv && i < 20; i++) wav_tick(ad, wv, (*tick)++);
}

// The per-fighter summary line and the report's rows.
typedef struct FighterRow {
    char name[32];
    s32 kind, costume;
    u32 performed, total, silent, unresolved, unhandled;
    char silent_moves[256], unres_moves[256], not_performed[256], unhandled_names[160], taunts[64], voice_bank[128];
    bool wrong_bank;
} FighterRow;

static void append(char *dst, size_t n, const char *s)
{
    size_t k = strlen(dst);
    if (k + strlen(s) + 2 < n) snprintf(dst + k, n - k, "%s%s", k ? "," : "", s);
}

// The bank a costume's voices should come from (its own where the game has one): a check of the wiring,
// not of the data (the adapters' rules). NULL: no costume bank to expect.
static bool expect_costume_bank(s32 kind, s32 costume, const char *bank)
{
    if (!bank[0]) return true;
    if (s_mgame == MGAME_SM4SH) {
        // (the fighters with costume voice banks: Cloud's and Little Mac's other costumes change only effects)
        static const char *const kVoiced[] = { "bayonetta", "kamui", "koopajr", "littlemac", "reflet", "wiifit" };
        bool voiced = false;
        for (u32 i = 0; i < SM_ARRAY_COUNT(kVoiced); i++) voiced |= kind >= 0 && kind < SM4SH_NKINDS_V117 && !strcmp(kSm4shKindNamesV117[kind], kVoiced[i]);
        s32 v = voiced ? sm4sh_audio_costume_variant(kind, costume) : 0;
        char want[16];
        snprintf(want, sizeof want, "_c%02d.nus3bank", (int)v);
        return v == 0 ? !strstr(bank, "_c0") || strstr(bank, "common") : strstr(bank, want) != NULL;
    }
    if (s_mgame == MGAME_ULTIMATE) {
        char want[16];
        snprintf(want, sizeof want, "_c%02d", (int)costume);
        const char *e = bank + strlen(bank);
        return strlen(bank) > 4 && !strcmp(e - 4, want);
    }
    return true;
}

static Manifest s_manifest;
static SessionContent s_content;

static const char *game_key(s32 g)
{
    static const char *const k[] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };
    return g >= 0 && g < 5 ? k[g] : "?";
}

static int audit_fighter(s32 mgame, const SessionFighter *sf, s32 costume, const char *moves, const char *wavdir, FighterRow *row,
                         Totals *tot)
{
    memset(row, 0, sizeof *row);
    snprintf(row->name, sizeof row->name, "%s", sf->fighter >= 0 ? s_manifest.f[sf->fighter].id : sf->label);
    row->kind = sf->kind;
    row->costume = costume;
    snprintf(s_voice_who, sizeof s_voice_who, "%s\t%d", row->name, (int)costume);
    // the fighter and the bodies its player brings (a form's banks are its own)
    s32 kinds[SM_PLAYER_BODIES], nk = 0;
    kinds[nk++] = sf->kind;
    const GameModule *gm = fsession_game_module(mgame);
    SmBodySpec b[SM_PLAYER_BODIES];
    u32 nb = gm && gm->bodies ? gm->bodies(sf->kind, b, SM_PLAYER_BODIES - 1) : 0;
    for (u32 j = 0; j < nb; j++) kinds[nk++] = b[j].kind;
    MatchKey k;
    memset(&k, 0, sizeof k);
    s32 si = s_content.default_stage[mgame];
    k.stage_game = fsession_sm_game(mgame);
    k.stage = si >= 0 ? s_content.stages[si].gkind : 0;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    for (s32 i = 0; i < nk && i < MATCH_KEY_CHARS; i++) {
        k.games[k.nchars] = fsession_sm_game(mgame);
        k.kinds[k.nchars++] = kinds[i];
    }
    char err[256];
    u64 hash;
    double ms;
    MatchAssets *as = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!as) {
        printf("%-8s %-14s LOAD FAILED: %s\n", game_key(mgame), row->name, err);
        return 1;
    }
    static Sim sim;
    sim_init(&sim, as, 7, SM_MAX_ENTITIES);
    s32 chr = asset_char_for(as, fsession_sm_game(mgame), sf->kind);
    SimSlot slot = { (CharId)chr, 0 };
    if (chr < 0 || !sim_start_match(&sim, &slot, 1)) {
        printf("%-8s %-14s START FAILED\n", game_key(mgame), row->name);
        match_assets_free(as);
        free(as);
        return 1;
    }
    sim_rules_enable(&sim, 99);
    sim.events = (SimEventSink){ sink, NULL };
    // who's who for the adapter: the bodies' own kinds
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++) s_who_kind[i] = -1;
    s_who_costume = costume;
    Adapter ad;
    if (!adapter_open(&ad, mgame, kinds, nk, costume)) printf("%-8s %-14s (no sound data)\n", game_key(mgame), row->name);
    Wav wv = { 0 };
    if (wavdir) {
        wv.cap = AU_RATE * 30;
        wv.buf = calloc((size_t)wv.cap * 2, sizeof(f32));
    }
    u64 tick = 0;
    SmPad idle;
    memset(&idle, 0, sizeof idle);
    for (s32 u = 0; u < 150; u++) {   // the entry, then standing
        s_evs.n = 0;
        sim_step_pads(&sim, &idle, 1);
        for (s32 i = 0; i < sim.world.nentities; i++) {
            const Entity *e = &sim.world.entities[i];
            if (e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_DORMANT) s_who_kind[i] = entity_char(&sim.world, e)->kind;
        }
        s_evs.n = 0;   // (the entry's sounds aren't audited)
    }
    if (s_verbose && mgame == MGAME_BRAWL) {   // the articles' sfx threads (brawl_sound.c runs them on the owner)
        const BrawlChar *c = brawl_char(&sim.world, &sim.world.entities[0]);
        for (u32 i = 0; i < c->narticles; i++) printf("    article %u: weapon kind %d, %u actions, %u subactions\n", i, (int)c->art[i].wn_kind, c->art[i].nactions, c->art[i].nsubs);
        for (u32 i = 0; i < c->narticles; i++)
            for (u32 s = 0; s < BRAWL_ART_SUBS; s++) {
                Declared d;
                memset(&d, 0, sizeof d);
                if (c->art[i].sub_sfx[s]) walk(world_script(&sim.world, c->art[i].sub_sfx[s]), brawl_op, &d);
                if (c->art[i].sub_sfx[s]) printf("    article %u sub %u: sfx thread, %u sound commands\n", i, s, d.plays);
            }
    }
    size_t sz = sim_state_size(&sim);
    u8 *snap = malloc(sz);
    sim_save(&sim, snap);
    s32 fwd = sim.world.entities[0].posture.facing < 0 ? -1 : 1;
    // the baselines: standing (every idle motion) and a jump (the aerials' own motions come on top)
    s32 base[MAX_MOTIONS], nbase = 0, abase[MAX_MOTIONS], nabase;
    for (s32 u = 0; u < 200; u++) {
        s_evs.n = 0;
        sim_step_pads(&sim, &idle, 1);
        add_set(base, &nbase, motion_of(&sim.world, &sim.world.entities[0]));
    }
    memcpy(abase, base, sizeof base);
    nabase = nbase;
    sim_load(&sim, snap);
    for (s32 u = 0; u < 90; u++) {
        SmPad p;
        memset(&p, 0, sizeof p);
        if (u < 3) p.buttons = mgame == MGAME_SSB64 ? SM_PAD_CU : SM_PAD_X;
        s_evs.n = 0;
        sim_step_pads(&sim, &p, 1);
        add_set(abase, &nabase, motion_of(&sim.world, &sim.world.entities[0]));
    }
    for (s32 m = 0; m < NMOVES; m++) {
        if (!has_move(mgame, m)) continue;
        if (moves && !move_wanted(moves, kMoves[m].name)) continue;
        MoveResult r;
        const s32 *bs = kMoves[m].cls == MV_AIR ? abase : base;
        s32 nbs = kMoves[m].cls == MV_AIR ? nabase : nbase;
        run_move(&sim, snap, m, fwd, bs, nbs, &ad, wavdir ? &wv : NULL, &tick, &r);
        row->total++;
        tot->moves++;
        bool taunt = kMoves[m].cls == MV_TAUNT;
        if (taunt) tot->taunts++;
        if (r.performed) {
            row->performed++;
            tot->performed++;
            if (taunt) {
                tot->taunts_performed++;
                if (r.plays) tot->taunts_sound++;
                append(row->taunts, sizeof row->taunts, r.plays ? kMoves[m].name + 6 : "(silent)");
            }
        } else {
            append(row->not_performed, sizeof row->not_performed, kMoves[m].name);
            tot->not_performed++;
        }
        if (r.performed && r.dec.plays > 0 && r.plays == 0) {
            row->silent++;
            tot->silent++;
            append(row->silent_moves, sizeof row->silent_moves, kMoves[m].name);
        }
        if (r.unresolved) {
            row->unresolved += r.unresolved;
            tot->unresolved_moves++;
            tot->unresolved_ids += r.unresolved;
            char b2[128];
            snprintf(b2, sizeof b2, "%s(%s)", kMoves[m].name, r.unres[0]);
            append(row->unres_moves, sizeof row->unres_moves, b2);
        }
        if (r.dec.unhandled) {
            row->unhandled += r.dec.unhandled;
            tot->unhandled_moves++;
            char tmp[160];
            snprintf(tmp, sizeof tmp, "%s", r.dec.unhandled_names);
            for (char *t = strtok(tmp, ","); t; t = strtok(NULL, ",")) append(row->unhandled_names, sizeof row->unhandled_names, t);
        }
        if (r.voice_bank[0] && !row->voice_bank[0]) snprintf(row->voice_bank, sizeof row->voice_bank, "%s", r.voice_bank);
        if (s_verbose)
            printf("    %-12s %-3s motions %2d  declared %2u (%u unhandled%s%s)  emitted %2u (voices %u, unresolved %u)  [%s]%s%s%s%s\n",
                   kMoves[m].name, r.performed ? "ok" : "--", (int)r.nmot, r.dec.plays, r.dec.unhandled, r.dec.unhandled ? ": " : "",
                   r.dec.unhandled_names, r.plays, r.voices, r.unresolved, r.states, r.nfirst ? "  " : "", r.nfirst ? r.first[0] : "",
                   r.nfirst > 1 ? "; " : "", r.nfirst > 1 ? r.first[1] : "");
    }
    row->wrong_bank = row->voice_bank[0] && !expect_costume_bank(sf->kind, costume, row->voice_bank);
    if (row->wrong_bank) tot->wrong_bank++;
    tot->fighters++;
    printf("%-8s %-14s c%d %2u/%-2u performed  silent %u%s%s  unresolved %u%s%s  unhandled %u%s%s  taunts [%s]  voices %s%s%s%s\n",
           game_key(mgame), row->name, (int)costume, row->performed, row->total, row->silent, row->silent ? ": " : "", row->silent_moves,
           row->unresolved, row->unresolved ? ": " : "", row->unres_moves, row->unhandled, row->unhandled ? ": " : "", row->unhandled_names,
           row->taunts, row->voice_bank[0] ? row->voice_bank : "-", row->wrong_bank ? " (WRONG BANK)" : "",
           row->not_performed[0] ? "  not performed: " : "", row->not_performed);
    fflush(stdout);
    if (wavdir && wv.buf && s_reel) {   // --reel: every fighter of the game in one file (main writes it)
        if (s_reel_wav.frames + wv.frames > s_reel_wav.cap) {
            s_reel_wav.cap = (s_reel_wav.frames + wv.frames) * 2;
            s_reel_wav.buf = realloc(s_reel_wav.buf, (size_t)s_reel_wav.cap * 2 * sizeof(f32));
        }
        memcpy(s_reel_wav.buf + 2 * (size_t)s_reel_wav.frames, wv.buf, (size_t)wv.frames * 2 * sizeof(f32));
        s_reel_wav.frames += wv.frames;
        free(wv.buf);
    } else if (wavdir && wv.buf) {
        char path[512];
        snprintf(path, sizeof path, "%s/%s_%s_c%02d.wav", wavdir, game_key(mgame), row->name, (int)costume);
        if (!au_wav_write_f32(path, wv.buf, wv.frames, 2, AU_RATE)) fprintf(stderr, "sndaudit: cannot write %s\n", path);
        free(wv.buf);
    }
    free(snap);
    adapter_close(&ad);
    match_assets_free(as);
    free(as);
    return 0;
}


// --- --hosts: one fighter's sounds on every game's stage ------------------------------------------------------
// For each game, its fighter (--fighter, default Mario) and a second of the same as the target, on each game's default stage in turn
// (its own and the four others': a mixed match's host), headless. From a standing start the fighter plays a jab, a forward tilt, a
// forward smash and its neutral special (the Fireball: a projectile) into the air, then a forward smash into the target at 60%
// ("launch": a tumble) and at 400% ("launch_far": the 60 ticks after the hit, short of the KO, which comes sooner or later, by the top
// or the side, as the stage's size has it), and the target put past the side blast zone ("ko": the KO's own sounds). Each move's sound plays (each game's play events, the hit sounds, Smash 4's
// sounds of the game's code) are named through the game's adapter as the app builds it (its stage when the stage is its game's;
// sndaudit's resolve: a sequence by its first choice that plays, so the run's rolls don't matter), and per move the set of names
// is compared with the one on the game's own stage: a sound missing on another stage, or one more, fails. The floor's own
// sounds (footsteps and landings by its material) are left out. A play no bank has fails too, and so do a launch or a KO whose
// target made no sound; Smash 4's launch must play its snd_se_common_futtobi_* and its KO snd_se_common_stage_fall. --wav DIR:
// each run's sound (the moves in turn) through the adapter and the mixer, DIR/hosts_<game>_on_<host>.wav. Exit 1 on a failure.
typedef struct HostSet {
    char name[48][96];
    u32 n;
    u32 voices;   // the mixer's voices started during the move (the fighter's set: both fighters' and the stage's)
} HostSet;
enum { HM_JAB, HM_FTILT, HM_FSMASH, HM_NSPECIAL, HM_LAUNCH, HM_FAR, HM_KO, HM_COUNT };
static const char *const kHostMoveNames[HM_COUNT] = { "jab", "ftilt", "fsmash", "nspecial", "launch", "launch_far", "ko" };
static const s32 kHostMoveTicks[HM_COUNT] = { 70, 70, 110, 150, 150, 150, 240 };

static void hs_add(HostSet *h, const char *nm)
{
    for (u32 i = 0; i < h->n; i++)
        if (!strcmp(h->name[i], nm)) return;
    if (h->n < SM_ARRAY_COUNT(h->name)) snprintf(h->name[h->n++], sizeof h->name[0], "%s", nm);
}

static bool hs_has(const HostSet *h, const char *nm)
{
    for (u32 i = 0; i < h->n; i++)
        if (!strcmp(h->name[i], nm)) return true;
    return false;
}

static bool hs_any(const HostSet *h, const char *part)
{
    for (u32 i = 0; i < h->n; i++)
        if (strstr(h->name[i], part)) return true;
    return false;
}

// The floor's own sounds (by its material, so another stage's floor sounds another way): footsteps and landings.
static bool host_floor_sound(const SimEvent *ev, const char *nm)
{
    const u32 *a = ev->args;
    if (s_mgame == MGAME_MELEE && ev->kind == MELEE_EV_SFX && (a[MSFX_FLAGS] & MSFX_F_STEP)) return true;
    if (s_mgame == MGAME_SM4SH && ev->kind == S4_EV_SE && ev->nargs > 1 && (a[1] & S4SE_F_STEP)) return true;
    if (s_mgame == MGAME_ULTIMATE && ev->kind == ULT_EV_SE && (a[USE_FLAGS] & (USE_F_STEP | USE_F_LANDING))) return true;
    return strcasestr(nm, "step") || strcasestr(nm, "landing") || strcasestr(nm, "_land");
}

// A sound play of the run and its name: the game's plays (resolve), its hit sounds and Smash 4's sounds of the game's code. false: not
// a play; *ok false: a play no bank has.
static bool host_play(Adapter *ad, const SimEvent *ev, char *nm, size_t nn, bool *ok)
{
    char bk[128];
    bool voice;
    *ok = true;
    // (a raw Brawl sound command with no sound id, as an article's 0A08 with no parameters: brawl_audio plays nothing for it)
    if (s_mgame == MGAME_BRAWL && ev->kind >= 0x0A00 && ev->kind <= 0x0A0A && brawl_voice_list(ev->kind) < 0 && !(ev->nargs >= 4 && ev->args[2] == 0))
        return false;
    if (classify(ev) == 1) {
        *ok = resolve(ad, ev, nm, nn, bk, sizeof bk, &voice);
        return true;
    }
    const bool hit = (s_mgame == MGAME_BRAWL && ev->kind == BRAWL_EV_HIT_SFX) || (s_mgame == MGAME_SM4SH && ev->kind == S4_EV_HIT_SE) ||
                     (s_mgame == MGAME_ULTIMATE && ev->kind == ULT_EV_HIT_SE);
    if (hit) {
        snprintf(nm, nn, "hit %u %u", (unsigned)ev->args[0], (unsigned)(ev->nargs > 1 ? ev->args[1] : 0));
        return true;
    }
    if (s_mgame == MGAME_SM4SH && ev->kind == S4_EV_COMMON_SE && ev->nargs >= 1) {
        u32 id = 0xFFFFFFFFu;
        if (ev->args[0] == S4_COMMON_KO_VOICE && ev->nargs >= 3) id = sm4sh_audio_ko_voice(ad->self, (s32)ev->args[2], ev->args[1]);
        const char *tn = NULL;
        *ok = id != 0xFFFFFFFFu && sm4sh_audio_sound_for(ad->self, id, ad->kind, ad->costume, &tn, NULL) != NULL;
        // (the blast's two screams by the name of the list's entry: which one is a draw of the gameplay stream, which the stages consume apart)
        snprintf(nm, nn, "KO voice %s%s%s", ev->args[1] == 2 ? "(star)" : "(blast)", *ok ? "" : " ?", *ok && tn && ev->args[1] == 2 ? tn : "");
        if (ev->args[0] == S4_COMMON_CLANK) *ok = true, snprintf(nm, nn, "common clank");
        return true;
    }
    return false;
}

// The main floor (the longest floor line): its middle and ends (stage units).
static void host_floor(const World *w, f32 *mid, f32 *y, f32 *l, f32 *r)
{
    const Stage *st = world_stage(w);
    f32 best = -1.0F;
    *mid = *y = *l = *r = 0.0F;
    for (s32 i = 0; i < stage_nlines_own(st); i++) {
        if (st->lines[i].kind != SM_LINE_FLOOR) continue;
        const Vec2 a = stage_line_p0(st, i), b = stage_line_p1(st, i);
        const f32 len = fabsf(b.x - a.x);
        if (len <= best) continue;
        best = len;
        *l = fminf(a.x, b.x), *r = fmaxf(a.x, b.x), *mid = 0.5F * (a.x + b.x), *y = fmaxf(a.y, b.y);
    }
}

static Entity *host_body(World *w, s32 port)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind == SM_KIND_FIGHTER && e->fighter.port == port && e->fighter.role == SM_BODY_LEADER) return e;
    }
    return NULL;
}

static s32 move_index(const char *name)
{
    for (s32 m = 0; m < NMOVES; m++)
        if (!strcmp(kMoves[m].name, name)) return m;
    return 0;
}

// One fighter's run on one host stage: each move's sounds into set[HM_*] (the target's apart, in tset). False: it didn't load.
static bool host_run(s32 mgame, const SessionFighter *sf, s32 host, const char *wavdir, HostSet *set, HostSet *tset, char *why, size_t wn)
{
    const s32 si = s_content.default_stage[host];
    if (si < 0) return snprintf(why, wn, "no stage"), false;
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = fsession_sm_game(host);
    k.stage = s_content.stages[si].gkind;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    k.games[0] = k.games[1] = fsession_sm_game(mgame);
    k.kinds[0] = k.kinds[1] = sf->kind;
    k.nchars = 2;
    char err[256];
    u64 hash;
    double ms;
    MatchAssets *as = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!as) return snprintf(why, wn, "assets: %s", err), false;
    static Sim sim;
    sim_init(&sim, as, 7, SM_MAX_ENTITIES);
    const s32 chr = asset_char_for(as, fsession_sm_game(mgame), sf->kind);
    SimSlot slots[2] = { { (CharId)chr, 0 }, { (CharId)chr, 1 } };
    if (chr < 0 || !sim_start_match(&sim, slots, 2)) {
        match_assets_free(as);
        free(as);
        return snprintf(why, wn, "the match didn't start"), false;
    }
    sim_rules_enable(&sim, 99);
    sim.events = (SimEventSink){ sink, NULL };
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++) s_who_kind[i] = -1;
    s_who_costume = 0;
    // the adapter as the app builds it (app/audio.c game_setup): the stage when it is the fighter's game's (the music left off)
    const s32 kinds[2] = { sf->kind, sf->kind };
    Adapter ad;
    bool have = adapter_open(&ad, mgame, kinds, 1, 0);
    if (have && host == mgame && mgame != MGAME_MELEE && mgame != MGAME_SSB64) {
        // (the adapter again with its stage: Brawl's, Smash 4's and Ultimate's stage sounds come with it)
        adapter_close(&ad);
        memset(&ad, 0, sizeof ad);
        au_mix_init(&ad.mix);
        ad.kind = sf->kind;
        AuSetup st;
        memset(&st, 0, sizeof st);
        for (s32 i = 0; i < AU_SETUP_FIGHTERS; i++) st.fighter_kinds[i] = -1;
        st.fighter_kinds[st.nfighters++] = sf->kind;
        st.who = who;
        st.stage = k.stage;
        if (mgame == MGAME_BRAWL) st.stage_name = match_brawl_stage(st.stage);
        if (mgame == MGAME_SM4SH) st.stage_name = match_sm4sh_stage(st.stage);
        if (mgame == MGAME_ULTIMATE) st.stage_name = match_ult_stage(st.stage);
        if (mgame == MGAME_BRAWL) { BrawlAudio *x = brawl_audio_create(&ad.mix, &st); if (x) ad.self = x, ad.g = brawl_audio_game(x); }
        if (mgame == MGAME_SM4SH) { Sm4shAudio *x = sm4sh_audio_create(&ad.mix, &st); if (x) ad.self = x, ad.g = sm4sh_audio_game(x); }
        if (mgame == MGAME_ULTIMATE) { UltAudio *x = ult_audio_create(&ad.mix, &st); if (x) ad.self = x, ad.g = ult_audio_game(x); }
        have = ad.self != NULL;
    }
    if (!have) {
        match_assets_free(as);
        free(as);
        return snprintf(why, wn, "no sound data"), false;
    }
    Wav wv = { 0 };
    if (wavdir) wv.cap = AU_RATE * 20, wv.buf = calloc((size_t)wv.cap * 2, sizeof(f32));
    u64 tick = 0;
    SmPad idle[2];
    memset(idle, 0, sizeof idle);
    World *w = &sim.world;
    f32 mid, fy, fl, fr;
    host_floor(w, &mid, &fy, &fl, &fr);
    const f32 ku = sm_units_to_stage(as, fsession_sm_game(mgame), w->rules.xg_size);   // stage units per fighter unit
    // both on the main floor before the first step: SSB64's fighters at Ultimate's start points fall through Final Destination's
    // floor (two of them, no Ultimate fighter with them; not a sound matter, reported apart)
    for (s32 p = 0; p < 2; p++)
        if (host_body(w, p)) sim_place_body(&sim, host_body(w, p), (mid + (p ? 0.3F : -0.3F) * (fr - fl)) / ku, (fy + 2.0F) / ku, p ? -1 : 1);
    for (s32 u = 0; u < 150; u++) {   // the entrance
        s_evs.n = 0;
        sim_step_pads(&sim, idle, 2);
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *e = &w->entities[i];
            if (e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_DORMANT) s_who_kind[i] = entity_char(w, e)->kind;
        }
    }
    Entity *p1 = host_body(w, 0), *p2 = host_body(w, 1);
    const f32 wid = p1 ? fmaxf(1.0F, p1->coll.diamond.right - p1->coll.diamond.left) : 5.0F;   // (the fighter's units)
    const size_t sz = sim_state_size(&sim);
    u8 *snap = malloc(sz);
    sim_save(&sim, snap);
    for (s32 m = 0; m < HM_COUNT; m++) {
        sim_load(&sim, snap);
        p1 = host_body(w, 0), p2 = host_body(w, 1);
        const bool target = m == HM_LAUNCH || m == HM_FAR;
        // the fighter in the middle of the main floor; the target in front of it (a launch, a KO), else at the floor's right end behind it
        // (the whiffs face left)
        const s32 face = target ? 1 : -1;
        if (p1) sim_place_body(&sim, p1, mid / ku, (fy + 2.0F) / ku, face);
        if (p2) sim_place_body(&sim, p2, target ? mid / ku + 1.6F * wid : (fr - 0.1F * (fr - fl)) / ku, (fy + 2.0F) / ku, -1);
        for (s32 u = 0; u < 60; u++) s_evs.n = 0, sim_step_pads(&sim, idle, 2);   // (landed and standing)
        if (target && p2) p2->fighter.percent = m == HM_FAR ? 400.0F : 60.0F;
        // the KO: the target put past the side blast zone, standing still (a KO off the top takes a mode some games draw: the star, the screen)
        if (m == HM_KO && p2) sim_place_body(&sim, p2, (world_stage(w)->blast.right + 20.0F) / ku, (fy + 20.0F) / ku, -1);
        const s32 mi = move_index(m == HM_JAB ? "jab" : m == HM_FTILT ? "ftilt" : m == HM_NSPECIAL ? "nspecial" : "fsmash");
        const s8 stocks0 = w->rules.stocks[1];
        s32 after = -1, hit_ticks = 0;
        const u32 started0 = ad.mix.started;
        for (s32 u = 0; u < kHostMoveTicks[m]; u++) {
            SmPad pads[2];
            memset(pads, 0, sizeof pads);
            if (m != HM_KO) move_pad(mgame, mi, u, face, &pads[0]);
            s_evs.n = 0;
            sim_step_pads(&sim, pads, 2);
            // the far launch: the launch's sounds, not the KO's (which comes on one stage and not on another of another size)
            const bool gone = p2 && (w->rules.stocks[1] < stocks0 || split_class(w, p2) == SM_SC_DEAD);
            if (m == HM_FAR && gone) break;
            if (m == HM_FAR && p2 && p2->fighter.percent > 400.0F && ++hit_ticks > 60) break;   // (60 ticks after the hit)
            for (u32 i = 0; i < s_evs.n; i++) {
                const SimEvent *ev = &s_evs.ev[i];
                char nm[96];
                bool ok;
                if (!host_play(&ad, ev, nm, sizeof nm, &ok) || host_floor_sound(ev, nm)) continue;
                if (!ok) {
                    char b2[110];
                    snprintf(b2, sizeof b2, "UNRESOLVED %s (event %#x)", nm, (unsigned)ev->kind);
                    snprintf(nm, sizeof nm, "%s", b2);
                }
                const Entity *oe = ev->entity >= 0 && ev->entity < w->nentities ? &w->entities[ev->entity] : NULL;
                hs_add(oe && oe == p2 ? &tset[m] : &set[m], nm);
            }
            wav_tick(&ad, wavdir ? &wv : NULL, tick++);
            if (after < 0 && w->rules.stocks[1] < stocks0) after = u;
            if (after >= 0 && u >= after + 150) break;
        }
        s_evs.n = 0;
        for (s32 i = 0; i < 20; i++) wav_tick(&ad, wavdir ? &wv : NULL, tick++);   // (a voice the adapter starts on its own clock: Melee's)
        set[m].voices = ad.mix.started - started0;
    }
    if (wavdir && wv.buf) {
        char path[512];
        snprintf(path, sizeof path, "%s/hosts_%s_on_%s.wav", wavdir, game_key(mgame), game_key(host));
        if (!au_wav_write_f32(path, wv.buf, wv.frames, 2, AU_RATE)) fprintf(stderr, "sndaudit: cannot write %s\n", path);
        free(wv.buf);
    }
    free(snap);
    adapter_close(&ad);
    match_assets_free(as);
    free(as);
    return true;
}

static void hs_print(const char *tag, const HostSet *h)
{
    printf("      %s:", tag);
    for (u32 i = 0; i < h->n; i++) printf(" [%s]", h->name[i]);
    printf("\n");
}

static int hosts_main(u32 have, const char *fighter, const char *wavdir)
{
    static const s32 kOrder[] = { MGAME_SSB64, MGAME_MELEE, MGAME_BRAWL, MGAME_SM4SH, MGAME_ULTIMATE };
    const char *id = fighter ? fighter : "mario";
    int bad = 0;
    for (u32 gi = 0; gi < SM_ARRAY_COUNT(kOrder); gi++) {
        const s32 g = kOrder[gi];
        if (!(have & (1u << g))) continue;
        s_mgame = g;
        const SessionFighter *sf = NULL;
        for (s32 r = 0; r < s_content.nroster && !sf; r++) {
            const SessionFighter *c = &s_content.roster[r];
            if (c->game == g && c->ok && !strcmp(c->fighter >= 0 ? s_manifest.f[c->fighter].id : c->label, id)) sf = c;
        }
        if (!sf) {
            printf("hosts: %s: no %s\n", game_key(g), id);
            continue;
        }
        static HostSet home[HM_COUNT], thome[HM_COUNT], set[HM_COUNT], tset[HM_COUNT];
        memset(home, 0, sizeof home), memset(thome, 0, sizeof thome);
        char why[300];
        if (!host_run(g, sf, g, wavdir, home, thome, why, sizeof why)) {
            printf("hosts: %s %s on its own stage: %s  FAIL\n", game_key(g), id, why);
            bad++;
            continue;
        }
        // the home run's own checks: every play named, the launch's and the KO's target heard; Smash 4's launch and KO sounds
        for (s32 m = 0; m < HM_COUNT; m++) {
            bool fail = hs_any(&home[m], "UNRESOLVED") || hs_any(&thome[m], "UNRESOLVED");
            if ((m == HM_LAUNCH || m == HM_FAR || m == HM_KO) && !thome[m].n) fail = true;
            if (g == MGAME_SM4SH && (m == HM_LAUNCH || m == HM_FAR) && !hs_any(&thome[m], "futtobi")) fail = true;
            if (g == MGAME_SM4SH && m == HM_KO && (!hs_any(&thome[m], "stage_fall") || !hs_has(&thome[m], "KO voice (blast)"))) fail = true;
            if ((home[m].n || thome[m].n) && !home[m].voices) fail = true;
            printf("hosts: %-8s %s home %-8s %-10s %2u sounds, target %2u, %2u voices%s\n", game_key(g), id, game_key(g), kHostMoveNames[m], home[m].n, thome[m].n,
                   home[m].voices, fail ? "  FAIL" : "");
            if (fail || s_verbose) hs_print("fighter", &home[m]), hs_print("target", &thome[m]);
            bad += fail;
        }
        for (u32 hi = 0; hi < SM_ARRAY_COUNT(kOrder); hi++) {
            const s32 h = kOrder[hi];
            if (h == g || !(have & (1u << h))) continue;
            memset(set, 0, sizeof set), memset(tset, 0, sizeof tset);
            if (!host_run(g, sf, h, wavdir, set, tset, why, sizeof why)) {
                printf("hosts: %s %s on %s's stage: %s  FAIL\n", game_key(g), id, game_key(h), why);
                bad++;
                continue;
            }
            for (s32 m = 0; m < HM_COUNT; m++) {
                for (s32 t = 0; t < 2; t++) {
                    const HostSet *a = t ? &thome[m] : &home[m], *b = t ? &tset[m] : &set[m];
                    char miss[600] = "", more[600] = "";
                    for (u32 i = 0; i < a->n; i++)
                        if (!hs_has(b, a->name[i])) append(miss, sizeof miss, a->name[i]);
                    for (u32 i = 0; i < b->n; i++)
                        if (!hs_has(a, b->name[i])) append(more, sizeof more, b->name[i]);
                    const bool fail = miss[0] || more[0] || hs_any(b, "UNRESOLVED");
                    if (fail || s_verbose)
                        printf("hosts: %-8s %s on %-8s %-10s %s %2u sounds (home %2u)%s%s%s%s%s\n", game_key(g), id, game_key(h), kHostMoveNames[m],
                               t ? "target " : "fighter", b->n, a->n, miss[0] ? "  missing: " : "", miss, more[0] ? "  extra: " : "", more, fail ? "  FAIL" : "");
                    bad += fail;
                }
                if (home[m].voices && !set[m].voices) {   // (its sounds named, none heard)
                    printf("hosts: %-8s %s on %-8s %-10s no voice started (home %u)  FAIL\n", game_key(g), id, game_key(h), kHostMoveNames[m], home[m].voices);
                    bad++;
                }
            }
            printf("hosts: %-8s %s on %-8s done\n", game_key(g), id, game_key(h));
            fflush(stdout);
        }
    }
    printf("hosts: %s\n", bad ? "FAIL" : "pass");
    return bad ? 1 : 0;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    const char *games_arg = "ssb64,melee,brawl,sm4sh,ultimate", *fighter = NULL, *moves = NULL, *md = NULL, *wavdir = NULL;
    s32 costume = -1;
    bool hosts = false;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&paths, argc, argv, &i)) continue;
        if (sm_cache_arg(argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--games") && i + 1 < argc) games_arg = argv[++i];
        else if (!strcmp(argv[i], "--fighter") && i + 1 < argc) fighter = argv[++i];
        else if (!strcmp(argv[i], "--costume") && i + 1 < argc) costume = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--moves") && i + 1 < argc) moves = argv[++i];
        else if (!strcmp(argv[i], "--md") && i + 1 < argc) md = argv[++i];
        else if (!strcmp(argv[i], "--wav") && i + 1 < argc) wavdir = argv[++i];
        else if (!strcmp(argv[i], "--sounds") && i + 1 < argc) s_voices = fopen(argv[++i], "a");
        else if (!strcmp(argv[i], "--reel")) s_reel = true;
        else if (!strcmp(argv[i], "--hosts")) hosts = true;
        else if (!strcmp(argv[i], "-v")) s_verbose = true;
        else {
            fprintf(stderr, "usage: sndaudit " GAMEDATA_USAGE " [--games LIST] [--fighter KIND] [--costume N] [--moves LIST] [--md FILE] [--wav DIR [--reel]] [--sounds FILE] [--hosts] [-v]\n");
            return 2;
        }
    }
    for (u32 i = 0; i < SM_ARRAY_COUNT(kUltHandled); i++) s_ult_crc[i] = macro_crc(kUltHandled[i]);
    for (u32 i = 0; i < SM_ARRAY_COUNT(kUltUnhandled); i++) s_ult_crc[SM_ARRAY_COUNT(kUltHandled) + i] = macro_crc(kUltUnhandled[i]);
    u32 want = gamedata_parse_games(games_arg);
    u32 have = gamedata_open(&paths, want);
    if (hosts && (have & want) != want) {   // (before the content load, which fails outright with no game at all)
        fprintf(stderr, "sndaudit: SKIP (--hosts needs every game's data asked for)\n");
        return 77;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        fprintf(stderr, "sndaudit: manifest: %s\n", err);
        return 1;
    }
    if (session_content_load(&s_content, &s_manifest, have, err, sizeof err)) {
        fprintf(stderr, "sndaudit: content: %s\n", err);
        return 1;
    }
    if (wavdir) sm_cache_mkdirs(wavdir);
    if (hosts) {   // (every game's data: each one's fighter on each one's stage)
        return hosts_main(have & want, fighter, wavdir);
    }
    FILE *out = md ? fopen(md, "w") : NULL;
    int bad = 0;
    static const s32 kOrder[] = { MGAME_SSB64, MGAME_MELEE, MGAME_BRAWL, MGAME_SM4SH, MGAME_ULTIMATE };
    for (u32 gi = 0; gi < SM_ARRAY_COUNT(kOrder); gi++) {
        s32 g = kOrder[gi];
        if (!(have & want & (1u << g))) continue;
        s_mgame = g;
        Totals tot;
        memset(&tot, 0, sizeof tot);
        static FighterRow rows[256];
        s32 nrows = 0;
        for (s32 r = 0; r < s_content.nroster && nrows < 256; r++) {
            const SessionFighter *sf = &s_content.roster[r];
            if (sf->game != g || !sf->ok) continue;
            const char *id = sf->fighter >= 0 ? s_manifest.f[sf->fighter].id : sf->label;
            if (fighter && strcmp(fighter, id)) continue;
            // costumes: the one asked for, else 0, and 1 for the fighters with a costume's own voices
            s32 cs[2] = { costume >= 0 ? costume : 0, -1 };
            if (costume < 0 && g == MGAME_SM4SH && sm4sh_audio_costume_variant(sf->kind, 1) > 0) cs[1] = 1;
            if (costume < 0 && g == MGAME_ULTIMATE && sf->kind < ULT_NKINDS) {
                static const char *const kVar[] = { "wiifit", "reflet", "kamui", "inkling", "ptrainer", "brave", "koopajr",
                                                    "cloud", "bayonetta", "master", "ike", "popo" };
                for (u32 q = 0; q < SM_ARRAY_COUNT(kVar); q++)
                    if (!strcmp(kUltKindNames[sf->kind], kVar[q])) cs[1] = 1;
            }
            for (s32 c = 0; c < 2; c++) {
                if (cs[c] < 0) continue;
                bad |= audit_fighter(g, sf, cs[c], moves, wavdir, &rows[nrows], &tot);
                nrows++;
            }
        }
        if (wavdir && s_reel && s_reel_wav.buf) {
            char path[512];
            snprintf(path, sizeof path, "%s/%s_reel%s%s.wav", wavdir, game_key(g), moves ? "_" : "", moves ? moves : "");
            for (char *c = path + strlen(wavdir); *c; c++)
                if (*c == ',') *c = '-';
            if (!au_wav_write_f32(path, s_reel_wav.buf, s_reel_wav.frames, 2, AU_RATE)) fprintf(stderr, "sndaudit: cannot write %s\n", path);
            else printf("sndaudit: %s (%.1f s)\n", path, (double)s_reel_wav.frames / AU_RATE);
            free(s_reel_wav.buf);
            memset(&s_reel_wav, 0, sizeof s_reel_wav);
        }
        printf("== %s: %u fighter runs, %u/%u moves performed, %u silent, %u with unresolved ids (%u ids), %u with unhandled commands, "
               "%u not performed, %u wrong voice banks; taunts %u/%u performed, %u with sound\n",
               game_key(g), tot.fighters, tot.performed, tot.moves, tot.silent, tot.unresolved_moves, tot.unresolved_ids, tot.unhandled_moves,
               tot.not_performed, tot.wrong_bank, tot.taunts_performed, tot.taunts, tot.taunts_sound);
        fflush(stdout);
        if (!out) continue;
        fprintf(out, "\n## %s\n\n%u fighter runs; %u of %u moves performed; %u silent; %u with unresolved ids (%u ids); %u with unhandled "
                     "commands; %u not performed; %u wrong voice banks; taunts %u of %u performed, %u with sound.\n\n",
                game_key(g), tot.fighters, tot.performed, tot.moves, tot.silent, tot.unresolved_moves, tot.unresolved_ids, tot.unhandled_moves,
                tot.not_performed, tot.wrong_bank, tot.taunts_performed, tot.taunts, tot.taunts_sound);
        fprintf(out, "| fighter | c | performed | silent (declared, none emitted) | unresolved | unhandled commands | not performed |\n");
        fprintf(out, "|---|---|---|---|---|---|---|\n");
        for (s32 i = 0; i < nrows; i++) {
            const FighterRow *r = &rows[i];
            if (!r->silent && !r->unresolved && !r->unhandled && !r->not_performed[0] && !r->wrong_bank) continue;
            fprintf(out, "| %s | %d | %u/%u | %s | %s | %s | %s |\n", r->name, (int)r->costume, r->performed, r->total, r->silent_moves,
                    r->unres_moves, r->unhandled_names, r->not_performed);
        }
    }
    if (out) fclose(out);
    return bad;
}
