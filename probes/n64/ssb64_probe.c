// ssb64_probe.c — SSB64 (US) probe: boots straight into a scripted VS match and logs
// per-tick fighter state.
//
// Two breakpoints (addresses from the decomp, see ssb64_layout.h):
//  - the scene switch in scManagerRunLoop: on the first hit we fill in the VS battle state
//    and set scene_curr = VSBattle, so there are no menus and no savestates. From reset,
//    the global RNG stream is then identical on every run.
//  - gcRunAll entry: runs once per game tick, after the controller read and before any
//    fighter process. We log the state left by the previous tick, then write this tick's
//    scripted inputs into gSYControllerDevices, the only thing fighters read input from
//    (ftMainProcUpdateInterrupt: button_hold and stick_range).
//
// Script format (one directive per line, '#' comments):
//   fighters <p0> [<p1> [<p2> [<p3>]]]   e.g. "fighters mario fox"; "-" leaves a port empty
//   stage <name>                          castle|sector|jungle|zebes|hyrule|yoster|pupupu|yamabuki|metal|last
//   percent <port> <value> [<tick>]       set percent_damage at the start of <tick> (default 0)
//   dummy <port>                          no-input port (neutral controller; no input lines allowed)
//   skip_entry                            fighters spawn in Wait/Fall and never play an entrance: sets
//                                         FTDesc.is_skip_entry and stubs ftCommonAppearSetStatus, which
//                                         the countdown intro (ifCommonEntryFocusThread) calls regardless
//   <tick> <port> <buttons> <stick_x> <stick_y>
//        buttons: '-' or letters from A B Z R L S (start) U D (C-up/down) l r (C-left/right)
//        inputs hold until the next line for that port. Ticks count gcRunAll calls
//        from the first one in the battle scene (the countdown included).
// Match options (TRACE.md §1; tools/emu_match.sh uses them, traces normally leave the defaults):
//   stocks <n>                            stock match with n stocks (default: the boot state's 3-minute time match)
//   time <minutes>                        time limit; 0 = none (with stocks: a stock match, timed unless 0)
//   cpu <port> [<level>]                  the port is a CPU (level 1-9, default 3)
//   costume <port> <n>                    the port's costume, 0-3 (the character select's C-button colours)
//   items on                              leave the items as the boot state has them (default: off)
//   items <rate> [<toggles>]              the item switch: appearance rate 1-5 (very low .. very high) and the
//                                         toggles (SCBattleState.item_toggles, hex, bit k = nITKind k; default
//                                         every common item)
//
// Play mode (probe_ctx.play, m64probe --play; tools/emu_match.sh): the scene-switch breakpoint,
// scVSBattleStartBattle (Final Destination's wallpaper patch, patch_last_wallpaper) and gcRunAll (the match's
// first tick logs the rules the game runs with: "ssb64 probe: match started: ...").
// The match is set up as above and then left alone: no trace, no inputs written, no stop at its end,
// so the controllers drive it and the game carries on to its results screen and menus.
//
// Hits (probes/TRACE.md §2.1), all from the decomp:
//  - per fighter: attack_colls (hitboxes, or grabboxes while is_catchstatus: ftMainSearchFighterCatch
//    tests the same colls), damage_colls (joint-space boxes), fighter-wide hit statuses and timers,
//    shield health/scale (ftCommonGuardUpdateShieldCollision scales the YRotN joint), and the
//    attacker's stale queue (SCPlayerData.stale_info, ftParamGetStale).
//  - detection events at the entry of ftMainUpdateDamageStatFighter (hit), ...ShieldStatFighter
//    (shield), ...AttackStatFighter (clank: two hitboxes met) and ...CatchStatFighter (grab
//    candidate; the nearest one is grabbed).
//  - resolution: ftMainProcParams applies the tick's accumulated hit results to one fighter. Its
//    entry snapshots the pending damage/shield/rebound fields; its return reads the outcome
//    (percent, hitlag_tics, status). ftCommonDamageInitDamageVars (entry: arguments; return:
//    hitstun_tics and the launch velocity) is the launch itself, called from ProcParams for hits
//    and from the thrown/capture code for throws.
//  SSB64 has no DI; hitlag SDI (ftCommonDamageCommonProcLagUpdate) shows in the position only.
//
// Weapons (probes/TRACE.md §2.2): every weapon GObj on the weapon link, in its order, as the
// top-level "items" list. Their ids are the probe's own spawn serial (wpManagerMakeWeapon's return:
// the n-th weapon made in the battle is id n). Contacts at the entry of ftMainUpdateDamageStatWeapon
// (hit), ...ShieldStatWeapon (shield), ...ReflectorStatWeapon (reflect), ...AbsorbStatWeapon
// (absorb), ...AttackStatWeapon (a clank with a fighter's hitbox) and wpProcessUpdateAttackStatWeapon
// (weapon against weapon), with the weapon's owning port as the attacker and its id as attacker_item.
// A fighter whose reflector is up (is_reflect) carries "reflect" with its FTSpecialColl.

#include <stdlib.h>
#include <string.h>

#include "padlock.h"
#include "probe.h"
#include "ssb64_layout.h"

// scManagerRunLoop: `lbu $v0, %lo(gSCManagerSceneData.scene_curr)($v0)` heads the scene switch.
#define SCENE_SWITCH_PC  (SYM_scManagerRunLoop + 0x2C0)
#define SCENE_SWITCH_OP  0x90424AD0u

#define FIGHTER_LINK 3   // nGCCommonLinkIDFighter
#define MAX_RNG_PER_TICK 256
#define MAX_PORTS 4
#define MAX_EVENTS 4096

// Controller button bits (include/PR/os_cont.h).
#define BTN_A 0x8000
#define BTN_B 0x4000
#define BTN_Z 0x2000
#define BTN_S 0x1000
#define BTN_L 0x0020
#define BTN_R 0x0010
#define BTN_CU 0x0008
#define BTN_CD 0x0004
#define BTN_CL 0x0002
#define BTN_CR 0x0001

typedef struct { long tick; int port; uint16_t buttons; int8_t sx, sy; } input_event;

#define MIPS_JR_RA 0x03E00008u
#define MIPS_NOP   0x00000000u

// Make a void function return immediately. Writes through the debugger invalidate the
// interpreter's cached code, so this takes effect on the next call.
static void stub_function(uint32_t addr)
{
    mem_w32(addr, MIPS_JR_RA);
    mem_w32(addr + 4, MIPS_NOP);
}

// Final Destination in the VS scene. grWallpaperMakeDecideKind (ref: ssb64 src/gr/grwallpaper.c) calls
// sc1PGameBossInitWallpaper for nGRKindLast, which lives in the 1P game's overlay: in the VS scene that address
// holds other code and the game dies at once (a reserved opcode). That call only adds the boss fight's changing
// backdrop over the stage's own wallpaper (grWallpaperMakeCommon, called next), so it becomes a NOP: the stage
// plays with its static wallpaper. ovl2 is loaded with the scene, so this is done at scVSBattleStartBattle,
// before the wallpaper is made; the sudden-death restart reuses the same code.
#define MIPS_JAL(addr) (0x0C000000u | (((addr) >> 2) & 0x03FFFFFFu))
static int patch_last_wallpaper(void)
{
    static uint32_t patched;   // (a battle that reuses the scene's code: already done)
    if (patched && mem_r32(patched) == MIPS_NOP) return 0;
    for (uint32_t a = SYM_grWallpaperMakeDecideKind; a < SYM_grWallpaperMakeDecideKind + 0x100; a += 4)
        if (mem_r32(a) == MIPS_JAL(SYM_sc1PGameBossInitWallpaper)) {
            mem_w32(a, MIPS_NOP);
            patched = a;
            return 0;
        }
    fputs("ssb64 probe: no Final Destination wallpaper call in grWallpaperMakeDecideKind; not the US ROM?\n", stderr);
    return 1;
}

#if SYM_ftMainProcParams_NRET != 1 || SYM_ftCommonDamageInitDamageVars_NRET != 1 || SYM_wpManagerMakeWeapon_NRET != 1
#error "hit hooks assume one return per hooked function"
#endif

// Sound (SSB64_PROBE_SFX set: a "sfx" list per tick; ssb64sim --sfx-out's counterpart): the FGM
// player's entries func_800269C0 (play), func_80026A10 (lbCommonMakePositionFGM's) with the id in
// $a0, and func_80026738 (stop a player), each with its caller.
#define SYM_FGM_PLAY 0x800269C0u
#define SYM_FGM_PLAY_POS 0x80026A10u
#define SYM_FGM_STOP 0x80026738u
#define MAX_SFX_PER_TICK 64
static struct { uint32_t id, site; int kind; } s_sfx[MAX_SFX_PER_TICK];   // kind 0 play, 1 positional, 2 stop
static int s_nsfx;

// Music off (m64probe --no-music, play mode only): the BGM sequence player's volume, the s16 N_ALCSPlayer.vol the game
// sets through syAudioSetBGMVolume / syAudioSetBGMVolumeFade (-> n_alCSPSetVol) and that scales every note it starts, is
// held at 0: each set is zeroed on entry ($a1), and the player's field is zeroed at every game loop pass and when a song
// starts (n_alCSPPlay). The VS battle never sets it itself (it only restores 0x7800 when the scene ends), so the field
// must be written. Sound effects use the SFX players and voices, which this doesn't touch. The volume lives in the audio
// player, not in anything the simulation reads: traces and play are unchanged apart from the music itself.
// ref: ssb64 src/sys/audio.c:syAudioSetBGMVolume, src/libultra/n_audio/n_cspsetvol.c:n_alCSPSetVol(seqp, s16 vol),
//      include/n_audio/n_libaudio.h N_ALCSPlayer (vol at +0x3A)
#define SYM_n_alCSPSetVol 0x8002FC10u
#define SYM_n_alCSPPlay 0x8002FDB0u
#define SYM_gSYAudioCSPlayers 0x8009D960u   // N_ALCSPlayer *[SYAUDIO_BGMPLAYERS_NUM]
#define CSPLAYER_VOL 0x3A
static int s_no_music;
// --bgm N: syAudioPlayBGM(0, N) done by hand ten seconds (600 gcRunAll passes) into the match: the request is two variables the audio
// thread polls (sSYAudioCSPlayerStatuses[0] = AL_PLAYING, sSYAudioBGMPlayingIDs[0] = N; src/sys/audio.c:syAudioPlayBGM).
#define SYM_sSYAudioCSPlayerStatuses 0x8009D970u   // u8 * (heap)
#define SYM_sSYAudioBGMPlayingIDs 0x8009D974u      // s32 * (heap)
static int s_bgm_req, s_bgm_pass;
static void bgm_player_mute(uint32_t seqp)
{
    if (seqp && mem_r16(seqp + CSPLAYER_VOL)) mem_w16(seqp + CSPLAYER_VOL, 0);
}
static uint32_t s_play_breakpoints[] = { SCENE_SWITCH_PC, SYM_scVSBattleStartBattle, SYM_gcRunAll, 0, 0, 0 };   // (slots 3, 4: music off)
static const uint32_t s_breakpoints[] = { SCENE_SWITCH_PC, SYM_scVSBattleStartBattle, SYM_gcRunAll,
                                          SYM_FGM_PLAY, SYM_FGM_PLAY_POS, SYM_FGM_STOP,
                                          SYM_syUtilsRandUShort, SYM_syUtilsRandFloat, SYM_syUtilsRandIntRange,
                                          SYM_ftMainUpdateDamageStatFighter, SYM_ftMainUpdateShieldStatFighter,
                                          SYM_ftMainUpdateAttackStatFighter, SYM_ftMainUpdateCatchStatFighter,
                                          SYM_ftMainProcParams, SYM_ftMainProcParams_RET0,
                                          SYM_ftCommonDamageInitDamageVars, SYM_ftCommonDamageInitDamageVars_RET0,
                                          SYM_wpManagerMakeWeapon_RET0, SYM_ftMainUpdateDamageStatWeapon,
                                          SYM_ftMainUpdateShieldStatWeapon, SYM_ftMainUpdateReflectorStatWeapon,
                                          SYM_ftMainUpdateAbsorbStatWeapon, SYM_ftMainUpdateAttackStatWeapon,
                                          SYM_wpProcessUpdateAttackStatWeapon,
                                          SYM_itManagerMakeItem_RET0, SYM_ftMainUpdateDamageStatItem,
                                          SYM_ftMainUpdateShieldStatItem, SYM_ftMainUpdateReflectorStatItem, 0 };

// Gameplay RNG draws (TRACE.md "rng"; ARCHITECTURE §5.1). Recorded at the entry of the two
// primitive draw functions: the site is the caller ($ra, less the delay slot) and the value is
// computed from the seed with the game's own LCG step, so no return breakpoint is needed.
// syUtilsRandIntRange draws through RandUShort; its entry breakpoint remembers the real caller
// and the range, and the nested RandUShort draw is attributed to that caller.
static struct { uint32_t site; uint32_t value; int32_t range; int is_float; } s_rng[MAX_RNG_PER_TICK];
static int s_nrng, s_rng_overflow;
static uint32_t s_intrange_site;
static int32_t s_intrange_range;

static int s_fkind[MAX_PORTS] = { -1, -1, -1, -1 };
static int s_gkind = K_GR_LAST;
#define K_GR_METAL 0x000D   // nGRKindMetal (Meta Crystal: a 1P stage, played through the VS scene like the others)
static input_event s_events[MAX_EVENTS];
static int s_nevents, s_next_event;
static int s_setup_done;
static int s_skip_entry;
static long s_tick = -1;   // index of the gcRunAll call now starting
static struct { uint16_t buttons; int8_t sx, sy; } s_held[MAX_PORTS];
static int s_dummy[MAX_PORTS];
static int s_cpu_level[MAX_PORTS];    // 0 = human, else "cpu" level 1-9
static int s_costume[MAX_PORTS];
static int s_stocks, s_time = -1;     // 0 / -1: not given
static int s_items_on, s_item_rate = -1;
static uint32_t s_item_toggles = 0xFFFFFu;
static int s_play;
#define MAX_PERCENT 64
static struct { long tick; int port; int32_t value; } s_percent[MAX_PERCENT];
static int s_npercent, s_next_percent;

// --- hit events (TRACE.md §2.1) ---
enum { EV_HIT, EV_SHIELD, EV_CLANK, EV_GRAB, EV_DAMAGE, EV_SHIELD_RESOLVE, EV_REBOUND, EV_REFLECT, EV_ABSORB };
static const char *const k_ev_name[] = { "hit", "shield", "clank", "grab", "damage", "shield_resolve", "rebound",
                                         "reflect", "absorb" };
#define MAX_HIT_EVENTS 64
#define DAMAGE_KIND_STANDALONE (-1000)   // hit_event.damage_kind of a launch not caused by a hit (throws)
typedef struct {
    int type, attacker, victim, hitbox, other;     // other: hurtbox (hit) or victim's hitbox (clank)
    int32_t damage, other_damage;
    int32_t shield_damage;                         // shield: hitbox shield_damage
    int32_t victim_hitstatus[4];                   // hit: fighter hitstatus, star, special, hurtbox
    int has_joint_pos;
    float joint_pos[3];                            // hit: the hurtbox joint's world origin, as just tested
    float box_pos[3], box_size;                    // grab: the grab box (a successful grab clears it this tick)
    // damage / shield_resolve / rebound
    int32_t percent_before, percent_after, status_before, status_after, hitlag;
    float kb_raw, kb_resist;
    int32_t angle, element, lr_in, damage_kind;
    int has_launch;
    struct { int32_t status_replace, damage, angle, lr, index, element, player_num; float knockback;
             uint32_t caller; int32_t status, hitstun, lr_out; float vel_air[2], vel_ground; } launch;
    int32_t shield_before, shield_after, shield_total;
    float rebound;
    int32_t push;
    // weapons (TRACE.md §2.2): the attacker (or the clank's victim) is a weapon with this id, -1 none
    int32_t attacker_item, victim_item;
    int32_t damage_resist;                         // reflect / absorb: the reflector's FTSpecialColl.damage_resist
} hit_event;
static hit_event s_hev[MAX_HIT_EVENTS];
static int s_nhev, s_hev_overflow;
static int32_t s_attacker_hitlag[MAX_PORTS];       // hitlag each fighter got as attacker this tick
// ftMainProcParams in progress (it does not nest)
static uint32_t s_pp_fp;
static int s_pp_event;                             // index into s_hev, or -1
static struct { uint32_t fp; int32_t attack_damage, push; float rebound; int32_t shield_before, shield_damage,
                shield_total, shield_player; } s_pp;
// ftCommonDamageInitDamageVars in progress
static uint32_t s_idv_fp;
static int s_idv_event;

static const struct { const char *name; int kind; } k_fighters[] = {
    { "mario", K_FT_MARIO }, { "fox", K_FT_FOX }, { "donkey", K_FT_DONKEY }, { "samus", K_FT_SAMUS },
    { "luigi", K_FT_LUIGI }, { "link", K_FT_LINK }, { "yoshi", K_FT_YOSHI }, { "captain", K_FT_CAPTAIN },
    { "kirby", K_FT_KIRBY }, { "pikachu", K_FT_PIKACHU }, { "purin", K_FT_PURIN }, { "ness", K_FT_NESS },
};
// nGRKind order (src/gr/grdef.h): the eight starters are contiguous from Castle.
static const char *k_stages[] = { "castle", "sector", "jungle", "zebes", "hyrule", "yoster", "pupupu", "yamabuki" };

// Weapons (probes/TRACE.md §2.2). The game has no weapon serial, so the probe numbers them: every
// weapon wpManagerMakeWeapon returns gets the next id, counted from 0 at the battle's start (the
// engine counts its weapons the same way, SSB64World.weapon_serial). The table maps a weapon's GObj
// to its id; a GObj reused by a later weapon takes the new id.
#define MAX_WEAPONS 64
static struct { uint32_t gobj; int32_t id; } s_wp[MAX_WEAPONS];
static int32_t s_wp_serial;
// nWPKind names (src/wp/wpdef.h)
static const char *const k_wp_kind[] = {
    "fireball", "blaster", "charge_shot", "samus_bomb", "cutter", "egg_throw", "yoshi_star", "boomerang",
    "spin_attack", "thunder_jolt_air", "thunder_jolt_ground", "thunder_head", "thunder_trail", "pk_fire",
    "pk_thunder_head", "pk_thunder_trail", "bullet_normal", "bullet_hard", "arwing_laser_2d", "arwing_laser_3d",
    "lgun_ammo", "fflower_flame", "star_rod_star", "iwark_rock", "nyars_coin", "lizardon_flame", "spear_swarm",
    "kamex_hydro", "starmie_swift", "dogas_smog", "hitokage_flame", "fushigibana_razor" };

static int32_t wp_id(uint32_t gobj)
{
    for (int i = 0; i < MAX_WEAPONS; i++)
        if (s_wp[i].gobj == gobj && gobj) return s_wp[i].id;
    return -1;
}

static void wp_register(uint32_t gobj)
{
    int slot = -1;
    for (int i = 0; i < MAX_WEAPONS && slot < 0; i++)
        if (s_wp[i].gobj == gobj) slot = i;
    for (int i = 0; i < MAX_WEAPONS && slot < 0; i++)
        if (!s_wp[i].gobj) slot = i;
    if (slot < 0) slot = s_wp_serial % MAX_WEAPONS;   // table full: forget the oldest-ish entry
    s_wp[slot].gobj = gobj;
    s_wp[slot].id = s_wp_serial++;
}

// A weapon's owning port (WPStruct.player), -1 for none (WEAPON_PORT_DEFAULT).
static int wp_port(uint32_t wp)
{
    int p = mem_r8(wp + WP_PLAYER);
    return p < K_PLAYERS_MAX ? p : -1;
}

// ref: wpmain.c wpMainGetStaledDamage
static int32_t wp_staled_damage(uint32_t wp)
{
    return (int32_t)((float)(int32_t)mem_r32(wp + WP_ATTACK_COLL + WPATK_DAMAGE) * mem_rf32(wp + WP_ATTACK_COLL + WPATK_STALE) +
                     0.999F);
}

static int parse_buttons(const char *s)
{
    int b = 0;
    if (!strcmp(s, "-")) return 0;
    for (; *s; s++) {
        switch (*s) {
        case 'A': b |= BTN_A; break;  case 'B': b |= BTN_B; break;  case 'Z': b |= BTN_Z; break;
        case 'R': b |= BTN_R; break;  case 'L': b |= BTN_L; break;  case 'S': b |= BTN_S; break;
        case 'U': b |= BTN_CU; break; case 'D': b |= BTN_CD; break;
        case 'l': b |= BTN_CL; break; case 'r': b |= BTN_CR; break;
        default: return -1;
        }
    }
    return b;
}

static int parse_script(FILE *f)
{
    char line[512];
    int lineno = 0;
    while (fgets(line, sizeof line, f)) {
        lineno++;
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        char *tok[8];
        int n = 0;
        for (char *t = strtok(line, " \t\r\n"); t && n < 8; t = strtok(NULL, " \t\r\n")) tok[n++] = t;
        if (n == 0) continue;
        if (!strcmp(tok[0], "fighters")) {
            for (int i = 1; i < n && i <= MAX_PORTS; i++) {
                s_fkind[i - 1] = -1;
                if (!strcmp(tok[i], "-")) continue;
                for (size_t k = 0; k < sizeof k_fighters / sizeof *k_fighters; k++)
                    if (!strcmp(tok[i], k_fighters[k].name)) s_fkind[i - 1] = k_fighters[k].kind;
                if (s_fkind[i - 1] < 0) { fprintf(stderr, "script:%d: unknown fighter %s\n", lineno, tok[i]); return 1; }
            }
        } else if (!strcmp(tok[0], "dummy") && n == 2) {
            int port = atoi(tok[1]);
            if (port < 0 || port >= MAX_PORTS) { fprintf(stderr, "script:%d: bad port\n", lineno); return 1; }
            s_dummy[port] = 1;
        } else if (!strcmp(tok[0], "percent") && (n == 3 || n == 4)) {
            long t = n == 4 ? atol(tok[3]) : 0;
            int port = atoi(tok[1]);
            if (s_npercent == MAX_PERCENT || port < 0 || port >= MAX_PORTS || t < 0 ||
                (s_npercent && t < s_percent[s_npercent - 1].tick)) {
                fprintf(stderr, "script:%d: bad percent line (ports 0-3, ticks in order)\n", lineno);
                return 1;
            }
            s_percent[s_npercent].tick = t;
            s_percent[s_npercent].port = port;
            s_percent[s_npercent].value = (int32_t)atol(tok[2]);   // percent_damage is an s32
            s_npercent++;
        } else if (!strcmp(tok[0], "skip_entry") && n == 1) {
            s_skip_entry = 1;
        } else if (!strcmp(tok[0], "stocks") && n == 2) {
            s_stocks = atoi(tok[1]);
            if (s_stocks < 1 || s_stocks > 99) { fprintf(stderr, "script:%d: stocks 1-99\n", lineno); return 1; }
        } else if (!strcmp(tok[0], "time") && n == 2) {
            s_time = atoi(tok[1]);
            if (s_time < 0 || s_time > 99) { fprintf(stderr, "script:%d: time 0-99 minutes\n", lineno); return 1; }
        } else if (!strcmp(tok[0], "cpu") && (n == 2 || n == 3)) {
            int port = atoi(tok[1]), level = n == 3 ? atoi(tok[2]) : 3;
            if (port < 0 || port >= MAX_PORTS || level < 1 || level > 9) {
                fprintf(stderr, "script:%d: cpu <port 0-3> [<level 1-9>]\n", lineno);
                return 1;
            }
            s_cpu_level[port] = level;
        } else if (!strcmp(tok[0], "costume") && n == 3) {
            int port = atoi(tok[1]), c = atoi(tok[2]);
            if (port < 0 || port >= MAX_PORTS || c < 0 || c > 3) { fprintf(stderr, "script:%d: costume <port 0-3> <0-3>\n", lineno); return 1; }
            s_costume[port] = c;
        } else if (!strcmp(tok[0], "items") && n == 2 && (!strcmp(tok[1], "on") || !strcmp(tok[1], "off"))) {
            s_items_on = !strcmp(tok[1], "on");
        } else if (!strcmp(tok[0], "items") && (n == 2 || n == 3) && atoi(tok[1]) >= 1 && atoi(tok[1]) <= 5) {
            s_items_on = 1;
            s_item_rate = atoi(tok[1]);
            if (n == 3) s_item_toggles = (uint32_t)strtoul(tok[2], NULL, 16);
        } else if (!strcmp(tok[0], "stage") && n == 2) {
            s_gkind = -1;
            if (!strcmp(tok[1], "last")) s_gkind = K_GR_LAST;
            if (!strcmp(tok[1], "metal")) s_gkind = K_GR_METAL;
            for (int k = 0; k < 8; k++)
                if (!strcmp(tok[1], k_stages[k])) s_gkind = K_GR_CASTLE + k;
            if (s_gkind < 0) { fprintf(stderr, "script:%d: unknown stage %s\n", lineno, tok[1]); return 1; }
        } else if (n == 5) {
            input_event *e = &s_events[s_nevents];
            int b = parse_buttons(tok[2]);
            if (s_nevents == MAX_EVENTS || b < 0) { fprintf(stderr, "script:%d: bad input line\n", lineno); return 1; }
            e->tick = atol(tok[0]);
            e->port = atoi(tok[1]);
            e->buttons = (uint16_t)b;
            e->sx = (int8_t)atoi(tok[3]);
            e->sy = (int8_t)atoi(tok[4]);
            if (e->port < 0 || e->port >= MAX_PORTS || (s_nevents && e->tick < s_events[s_nevents - 1].tick)) {
                fprintf(stderr, "script:%d: bad port or ticks out of order\n", lineno);
                return 1;
            }
            s_nevents++;
        } else {
            fprintf(stderr, "script:%d: unrecognized line\n", lineno);
            return 1;
        }
    }
    for (int i = 0; i < s_nevents; i++)
        if (s_dummy[s_events[i].port]) {
            fprintf(stderr, "script: port %d is a dummy but has input lines\n", s_events[i].port);
            return 1;
        }
    return 0;
}

// The character select's costume for colour n (C-button order): dFTParamCostumeIDs[fkind].royal[n]
// (ref: ssb64 src/ft/ftparam.c:ftParamGetCostumeCommonID). Identity but for Link and Captain Falcon.
static int costume_id(int fkind, int n)
{
    static const uint8_t link[4] = { 0, 2, 3, 1 }, captain[4] = { 0, 4, 1, 3 };
    if (fkind == K_FT_LINK) return link[n];
    if (fkind == K_FT_CAPTAIN) return captain[n];
    return n;
}

// The tick lock (play mode with m64probe --lock-router; padlock.h, docs/PLAYTEST.md §10): each match tick's pads from the
// router, written over gSYControllerDevices at gcRunAll, where trace mode writes its script's: button_hold and
// stick_range, and the tap / update / release words as the tick's change of hold (the fighters derive their own taps
// from hold, but the pause check reads the controller's). Human ports only (a CPU port's pad is the game's CPU's).
static PlLock s_lock;
static int s_lock_on;
static FILE *s_lock_log;
static uint16_t s_lock_prev[MAX_PORTS];

static void lock_close(void)
{
    if (!s_lock_on) return;
    PlLock *l = &s_lock;
    fprintf(stderr, "ssb64 probe: tick lock: %llu ticks (%llu fixed here, %llu followed, %llu stale, %llu without the router); rtt avg %.0f us "
            "max %.0f us; follower age avg %.2f ms max %.2f ms\n", (unsigned long long)l->n_ok, (unsigned long long)l->n_first,
            (unsigned long long)l->n_follow, (unsigned long long)l->n_stale, (unsigned long long)l->n_live,
            l->n_ok ? (double)l->rtt_sum_ns / (double)l->n_ok * 1e-3 : 0.0, (double)l->rtt_max_ns * 1e-3,
            l->n_follow ? (double)l->age_sum_us / (double)l->n_follow * 1e-3 : 0.0, (double)l->age_max_us * 1e-3);
    pllock_close(l);
    s_lock_on = 0;
    if (s_lock_log) fclose(s_lock_log);
    s_lock_log = NULL;
}

static void lock_inject(long tick)
{
    static int was_ok = 1;
    if (tick == 0) pllock_new_match(&s_lock);
    PlTickRow row;
    memset(&row, 0, sizeof row);
    PlLockStatus st = pllock_get(&s_lock, (uint32_t)tick, 0, &row);   // (may wait: the other side's arrival at tick 0, the router's pacing)
    if ((st == PLL_OK) != was_ok) {
        was_ok = st == PLL_OK;
        fprintf(stderr, "ssb64 probe: tick lock: tick %ld: %s\n", tick, was_ok ? "the router answers again" : "the router is silent: neutral pads until it answers");
    }
    if (s_lock_log) pllock_log_row(s_lock_log, &s_lock, (uint32_t)tick, st, &row);
    for (int p = 0; p < MAX_PORTS; p++) {
        if (s_fkind[p] < 0 || s_cpu_level[p]) continue;
        PlPad pad = { .connected = true };   // (neutral when the router is silent or has no pad there)
        if (st == PLL_OK && row.pad[p].connected) pad = row.pad[p];
        uint16_t hold = pl_n64_hold(&pad), prev = s_lock_prev[p];
        uint16_t tap = (uint16_t)(hold & ~prev), rel = (uint16_t)(prev & ~hold);
        s_lock_prev[p] = hold;
        uint32_t c = SYM_gSYControllerDevices + (uint32_t)p * SYCONTROLLER_SIZE;
        mem_w16(c + SYCONTROLLER_BUTTON_HOLD, hold);
        mem_w16(c + SYCONTROLLER_BUTTON_TAP, tap);
        mem_w16(c + SYCONTROLLER_BUTTON_UPDATE, tap);
        mem_w16(c + SYCONTROLLER_BUTTON_RELEASE, rel);
        mem_w8(c + SYCONTROLLER_STICK_RANGE, (uint8_t)pl_n64_stick(&pad, 0));
        mem_w8(c + SYCONTROLLER_STICK_RANGE + 1, (uint8_t)pl_n64_stick(&pad, 1));
    }
}

static int init(probe_ctx *ctx)
{
    s_play = ctx->play;
    if (ctx->play && ctx->lock_port) {
        if (pllock_open(&s_lock, PL_ROLE_EMU, (uint16_t)ctx->lock_port)) {
            s_lock_on = 1;
            if (ctx->lock_log && !(s_lock_log = fopen(ctx->lock_log, "w"))) fprintf(stderr, "ssb64 probe: cannot write %s\n", ctx->lock_log);
            atexit(lock_close);
            fprintf(stderr, "ssb64 probe: tick lock: pads of each match tick from the router (127.0.0.1:%d)\n", ctx->lock_port);
        } else {
            fprintf(stderr, "ssb64 probe: tick lock: no socket for the router's client port %d\n", ctx->lock_port);
        }
    }
    if (ctx->play && ctx->bgm) s_bgm_req = ctx->bgm;
    if (ctx->play && ctx->no_music) {
        s_no_music = 1;
        s_play_breakpoints[3] = SYM_n_alCSPSetVol;
        s_play_breakpoints[4] = SYM_n_alCSPPlay;
    }
    if (!ctx->inputs) { fputs("ssb64 probe: --inputs script is required\n", stderr); return 1; }
    if (parse_script(ctx->inputs)) return 1;
    if (s_fkind[0] < 0 && s_fkind[1] < 0 && s_fkind[2] < 0 && s_fkind[3] < 0) {
        fputs("ssb64 probe: script needs a 'fighters' line\n", stderr);
        return 1;
    }
    return 0;
}

static void setup_battle(void)
{
    const uint32_t bs = SYM_gSCManagerTransferBattleState;
    int humans = 0, cpus = 0;
    for (int p = 0; p < MAX_PORTS; p++) {
        uint32_t pl = bs + BS_PLAYERS + (uint32_t)p * SCPLAYER_SIZE;
        if (s_fkind[p] < 0) {
            mem_w8(pl + SCPLAYER_PKIND, K_PKIND_NOT);
            continue;
        }
        int cpu = s_cpu_level[p] > 0;
        cpus += cpu;
        humans += !cpu;
        mem_w8(pl + SCPLAYER_PKIND, cpu ? K_PKIND_COM : K_PKIND_MAN);
        if (cpu) mem_w8(pl + SCPLAYER_LEVEL, (uint8_t)s_cpu_level[p]);
        mem_w8(pl + SCPLAYER_FKIND, (uint8_t)s_fkind[p]);
        mem_w8(pl + SCPLAYER_TEAM, (uint8_t)p);
        mem_w8(pl + SCPLAYER_PLAYER, (uint8_t)p);
        mem_w8(pl + SCPLAYER_COSTUME, (uint8_t)costume_id(s_fkind[p], s_costume[p]));
        mem_w8(pl + SCPLAYER_SHADE, 0);
        // As the VS character select leaves them (ref: ssb64 src/mn/mnplayers/mnplayersvs.c): a CPU
        // takes the "CP" emblem colour and tag (GMCOMMON_PLAYERS_MAX).
        mem_w8(pl + SCPLAYER_COLOR, (uint8_t)(cpu ? MAX_PORTS : p));
        mem_w8(pl + SCPLAYER_TAG, (uint8_t)(cpu ? MAX_PORTS : p));
        if (s_stocks || s_time >= 0) mem_w8(pl + SCPLAYER_IS_SINGLE_STOCKICON, s_stocks ? 0 : 1);
    }
    mem_w8(bs + BS_PL_COUNT, (uint8_t)humans);
    mem_w8(bs + BS_CP_COUNT, (uint8_t)cpus);
    // A stock match with a time limit has both rule bits, as the 1P game's matches do: the timer runs only with
    // GAMERULE_TIME (ref: ssb64 src/if/ifcommon.c:ifCommonTimerMakeDigits, ifCommonTimerFuncRun) and the stocks only
    // with GAMERULE_STOCK (src/ft/ftcommon/ftcommondead.c). The VS menu never makes this pair: at time-up the game
    // ranks by KOs minus falls (scVSBattleSetScoreCheckSuddenDeath), and its results screen shows a stock match.
    if (s_stocks) {
        mem_w8(bs + BS_GAME_RULES, K_GAMERULE_STOCK | (s_time > 0 ? K_GAMERULE_TIME : 0));
        mem_w8(bs + BS_STOCKS, (uint8_t)(s_stocks - 1));   // the menu's value: stocks after the first
    } else if (s_time >= 0) {
        mem_w8(bs + BS_GAME_RULES, K_GAMERULE_TIME);
    }
    // Time 0 = no limit.
    if (s_time >= 0 || s_stocks)
        mem_w8(bs + BS_TIME_LIMIT, (uint8_t)(s_time > 0 ? s_time : K_TIMELIMIT_INFINITE));
    // Items off: they draw from the same RNG stream as everything else and add nothing yet.
    if (!s_items_on) {
        mem_w32(bs + BS_ITEM_TOGGLES, 0);
        mem_w8(bs + BS_ITEM_APPEARANCE_RATE, 0);
    } else if (s_item_rate > 0) {
        mem_w32(bs + BS_ITEM_TOGGLES, s_item_toggles);
        mem_w8(bs + BS_ITEM_APPEARANCE_RATE, (uint8_t)s_item_rate);
    }

    mem_w8(SYM_gSCManagerSceneData + SCDATA_GKIND, (uint8_t)s_gkind);
    mem_w8(SYM_gSCManagerSceneData + SCDATA_SCENE_CURR, K_SCENE_VSBATTLE);
}

static void write_f3(FILE *o, const char *key, uint32_t addr)
{
    fprintf(o, "\"%s\":[%.9g,%.9g,%.9g]", key, mem_rf32(addr), mem_rf32(addr + 4), mem_rf32(addr + 8));
}

static const char *status_name(int32_t id)
{
    if (id >= 0 && id < (int32_t)(sizeof kSSB64CommonStatusNames / sizeof *kSSB64CommonStatusNames))
        return kSSB64CommonStatusNames[id];
    return ""; // character-specific (>= K_STATUS_SPECIAL_START): names not generated yet
}

static int fp_port(uint32_t fp) { return mem_r8(fp + FT_PLAYER); }
static int bits8(uint32_t a, uint8_t mask) { return (mem_r8(a) & mask) != 0; }

// Port of the fighter created as player_num (FTStruct.player_num), or -1.
static int port_of_player_num(int32_t num)
{
    uint32_t bs = mem_r32(SYM_gSCManagerBattleState);
    for (int p = 0; p < MAX_PORTS; p++) {
        uint32_t gobj = mem_r32(bs + BS_PLAYERS + (uint32_t)p * SCPLAYER_SIZE + SCPLAYER_FIGHTER_GOBJ);
        if (s_fkind[p] >= 0 && gobj && (int32_t)mem_r32(mem_r32(gobj + GOBJ_USER_DATA) + FT_PLAYER_NUM) == num) return p;
    }
    return -1;
}

static const char *hitstatus_name(int32_t h)
{
    switch (h) {
    case K_HITSTATUS_NONE: return "none";
    case K_HITSTATUS_NORMAL: return "normal";
    case K_HITSTATUS_INVINCIBLE: return "invincible";
    case K_HITSTATUS_INTANGIBLE: return "intangible";
    }
    return "?";
}

// Active attack_colls: hitboxes, or grab boxes while the fighter's status is a grab
// (ftMainSearchFighterCatch tests the same colls when is_catchstatus is set).
static void dump_attack_colls(FILE *o, uint32_t fp)
{
    int catching = bits8(fp + FT_IS_CATCHSTATUS_BYTE, FT_IS_CATCHSTATUS_MASK);
    fprintf(o, "\"%s\":[", catching ? "grabboxes" : "hitboxes");
    int first = 1;
    for (uint32_t i = 0; i < FTATK_NUM; i++) {
        uint32_t a = fp + FT_ATTACK_COLLS + i * FTATK_SIZE;
        int32_t state = (int32_t)mem_r32(a + FTATK_STATE);
        if (state == K_ATTACK_STATE_OFF) continue;
        fprintf(o, "%s{\"id\":%u,\"group\":%u,\"bone\":%d,", first ? "" : ",", i, mem_r32(a + FTATK_GROUP_ID),
                (int32_t)mem_r32(a + FTATK_JOINT_ID));
        write_f3(o, "pos", a + FTATK_POS_CURR);
        fputc(',', o);
        write_f3(o, "pos_prev", a + FTATK_POS_PREV);
        fprintf(o, ",\"size\":%.9g,\"damage\":%d,\"angle\":%d,\"kbg\":%d,\"bkb\":%d,\"wkb\":%d,\"element\":%d,"
                   "\"shield_damage\":%d,\"flags\":[",
                mem_rf32(a + FTATK_SIZE_F), (int32_t)mem_r32(a + FTATK_DAMAGE), (int32_t)mem_r32(a + FTATK_ANGLE),
                (int32_t)mem_r32(a + FTATK_KB_SCALE), (int32_t)mem_r32(a + FTATK_KB_BASE),
                (int32_t)mem_r32(a + FTATK_KB_WEIGHT), (int32_t)mem_r32(a + FTATK_ELEMENT),
                (int32_t)mem_r32(a + FTATK_SHIELD_DAMAGE));
        int nf = 0;
        if (bits8(a + FTATK_IS_HIT_GROUND_BYTE, FTATK_IS_HIT_GROUND_MASK)) fprintf(o, "%s\"ground\"", nf++ ? "," : "");
        if (bits8(a + FTATK_IS_HIT_AIR_BYTE, FTATK_IS_HIT_AIR_MASK)) fprintf(o, "%s\"air\"", nf++ ? "," : "");
        if (bits8(a + FTATK_CAN_REBOUND_BYTE, FTATK_CAN_REBOUND_MASK)) fprintf(o, "%s\"rebound\"", nf++ ? "," : "");
        if (bits8(a + FTATK_IS_SCALE_POS_BYTE, FTATK_IS_SCALE_POS_MASK)) fprintf(o, "%s\"scale_pos\"", nf++ ? "," : "");
        // Victims recorded against this hitbox (GMAttackRecord) with a hurt or shield interaction.
        fputs("],\"hit\":[", o);
        int nh = 0;
        for (uint32_t r = 0; r < FTATK_RECORDS_NUM; r++) {
            uint32_t rec = a + FTATK_RECORDS + r * GMATKREC_SIZE;
            uint32_t vg = mem_r32(rec + GMATKREC_VICTIM_GOBJ);
            if (!vg) continue;
            uint32_t fl = rec + GMATKREC_FLAGS;
            if (!bits8(fl + GMHITFLAGS_HURT_BYTE, GMHITFLAGS_HURT_MASK) && !bits8(fl + GMHITFLAGS_SHIELD_BYTE, GMHITFLAGS_SHIELD_MASK))
                continue;
            fprintf(o, "%s%d", nh++ ? "," : "", fp_port(mem_r32(vg + GOBJ_USER_DATA)));
        }
        fprintf(o, "],\"x\":{\"ssb64\":{\"state\":%d,", state);
        write_f3(o, "offset", a + FTATK_OFFSET);
        fprintf(o, ",\"motion_attack_id\":%u,\"motion_count\":%u,\"records\":[",
                (mem_r32(a + FTATK_MOTION_ATTACK_ID_WORD) >> FTATK_MOTION_ATTACK_ID_SHIFT) & FTATK_MOTION_ATTACK_ID_WMASK,
                mem_r16(a + FTATK_MOTION_COUNT));
        int nr = 0;
        for (uint32_t r = 0; r < FTATK_RECORDS_NUM; r++) {
            uint32_t rec = a + FTATK_RECORDS + r * GMATKREC_SIZE;
            uint32_t vg = mem_r32(rec + GMATKREC_VICTIM_GOBJ);
            if (!vg) continue;
            // victim port and the GMHitFlags word as stored (hurt, shield, reflect, absorb, group, rehit)
            fprintf(o, "%s{\"victim\":%d,\"flags\":%u}", nr++ ? "," : "", fp_port(mem_r32(vg + GOBJ_USER_DATA)),
                    mem_r32(rec + GMATKREC_FLAGS));
        }
        fputs("]}}}", o);
        first = 0;
    }
    fputs("],", o);
}

static void dump_hits(FILE *o, int port, uint32_t fp)
{
    dump_attack_colls(o, fp);
    // Hurtboxes: boxes in joint space (gmCollisionTestRectangle). pos is the joint's world origin
    // from its FTParts matrix, printed only while the game marks that matrix computed.
    fputs("\"hurtboxes\":[", o);
    int first = 1;
    for (uint32_t i = 0; i < FT_DAMAGE_COLLS_NUM; i++) {
        uint32_t d = fp + FT_DAMAGE_COLLS + i * FTDMG_SIZE;
        int32_t hs = (int32_t)mem_r32(d + FTDMG_HITSTATUS);
        if (hs == K_HITSTATUS_NONE) break;   // the list ends at the first unused entry (ftParamGetBestHitStatusPart)
        fprintf(o, "%s{\"id\":%u,\"bone\":%d,\"shape\":\"box\",", first ? "" : ",", i, (int32_t)mem_r32(d + FTDMG_JOINT_ID));
        write_f3(o, "offset", d + FTDMG_OFFSET);
        fputc(',', o);
        write_f3(o, "size", d + FTDMG_SIZE_V);
        uint32_t joint = mem_r32(d + FTDMG_JOINT);
        uint32_t parts = joint ? mem_r32(joint + DOBJ_USER_DATA) : 0;
        if (parts && mem_r8(parts + FTPARTS_MTX_VALID)) {
            fputc(',', o);
            write_f3(o, "pos", parts + FTPARTS_MTX_TRANSLATE + 0x30);
        }
        fprintf(o, ",\"state\":\"%s\",\"x\":{\"ssb64\":{\"placement\":%d,\"grabbable\":%d}}}", hitstatus_name(hs),
                (int32_t)mem_r32(d + FTDMG_PLACEMENT), (int32_t)mem_r32(d + FTDMG_IS_GRABBABLE));
        first = 0;
    }
    // Fighter-wide statuses: the most protective of the three, in ftParamGetBestHitStatusAll's order.
    int32_t hs = (int32_t)mem_r32(fp + FT_HITSTATUS), star = (int32_t)mem_r32(fp + FT_STAR_HITSTATUS),
            special = (int32_t)mem_r32(fp + FT_SPECIAL_HITSTATUS);
    int32_t best = hs;
    if (best < star) best = star;
    if (best < special) best = special;
    fprintf(o, "],\"body\":{\"state\":\"%s\",\"intangible\":%d,\"invincible\":%d,\"x\":{\"ssb64\":{\"hitstatus\":%d,"
               "\"star_hitstatus\":%d,\"special_hitstatus\":%d,\"star_invincible\":%d,\"ghost\":%d}}},",
            hitstatus_name(best), (int32_t)mem_r32(fp + FT_INTANGIBLE_TICS), (int32_t)mem_r32(fp + FT_INVINCIBLE_TICS),
            hs, star, special, (int32_t)mem_r32(fp + FT_STAR_INVINCIBLE_TICS), bits8(fp + FT_IS_GHOST_BYTE, FT_IS_GHOST_MASK));
    // Shield: health (s32) and the YRotN joint's scale, which ftCommonGuardUpdateShieldCollision sets.
    uint32_t yrot = mem_r32(fp + FT_JOINTS + 4 * K_JOINT_YROTN);
    fprintf(o, "\"shield\":{\"active\":%s,\"health\":%d", bits8(fp + FT_IS_SHIELD_BYTE, FT_IS_SHIELD_MASK) ? "true" : "false",
            (int32_t)mem_r32(fp + FT_SHIELD_HEALTH));
    if (yrot) fprintf(o, ",\"size\":%.9g", mem_rf32(yrot + DOBJ_SCALE));
    // Reflector (FTStruct.is_reflect with its FTSpecialColl), only while it is up (TRACE.md §2.1).
    uint32_t spc = mem_r32(fp + FT_SPECIAL_COLL);
    if (bits8(fp + FT_IS_REFLECT_BYTE, FT_IS_REFLECT_MASK) && spc) {
        fprintf(o, "},\"reflect\":{\"active\":true,\"size\":%.9g,\"x\":{\"ssb64\":{\"kind\":%d,\"joint\":%d,",
                mem_rf32(spc + FTSPC_SIZE), (int32_t)mem_r32(spc + FTSPC_KIND), (int32_t)mem_r32(spc + FTSPC_JOINT_ID));
        write_f3(o, "offset", spc + FTSPC_OFFSET);
        fputc(',', o);
        write_f3(o, "size", spc + FTSPC_SIZE);
        fprintf(o, ",\"damage_resist\":%d}}", (int32_t)mem_r32(spc + FTSPC_DAMAGE_RESIST));
    }
    // Stale queue: the SCPlayerData.stale_info ring; stale_id is the slot written next (ftParamUpdateStaleQueue).
    uint32_t pl = mem_r32(SYM_gSCManagerBattleState) + BS_PLAYERS + (uint32_t)port * SCPLAYER_SIZE;
    fputs("},\"stale\":{\"queue\":[", o);
    for (uint32_t i = 0; i < SCPLAYER_STALE_NUM; i++) {
        uint32_t e = pl + SCPLAYER_STALE_INFO + i * SCPLAYER_STALE_SIZE;
        fprintf(o, "%s{\"move\":%u,\"instance\":%u}", i ? "," : "", mem_r16(e), mem_r16(e + 2));
    }
    fprintf(o, "],\"next\":%u},", mem_r32(pl + SCPLAYER_STALE_ID));
}

static void dump_events(FILE *o)
{
    if (!s_nhev && !s_hev_overflow) return;
    fputs(",\"events\":[", o);
    for (int i = 0; i < s_nhev; i++) {
        const hit_event *e = &s_hev[i];
        // The attacker's push branch is a rebound only when attack_rebound was set (a grounded clank).
        const char *name = e->type == EV_REBOUND && e->rebound == 0.0f ? "shield_push" : k_ev_name[e->type];
        fprintf(o, "%s{\"type\":\"%s\"", i ? "," : "", name);
        if (e->attacker >= 0) fprintf(o, ",\"attacker\":%d", e->attacker);
        if (e->attacker_item >= 0) fprintf(o, ",\"attacker_item\":%d", e->attacker_item);
        if (e->victim >= 0) fprintf(o, ",\"victim\":%d", e->victim);
        if (e->victim_item >= 0) fprintf(o, ",\"victim_item\":%d", e->victim_item);
        switch (e->type) {
        case EV_REFLECT:
        case EV_ABSORB:
            fprintf(o, ",\"damage\":%d,\"x\":{\"ssb64\":{\"damage_resist\":%d}}", e->damage, e->damage_resist);
            break;
        case EV_HIT:
            fprintf(o, ",\"hitbox\":%d,\"hurtbox\":%d,\"damage\":%d,\"x\":{\"ssb64\":{\"hitstatus\":[%d,%d,%d,%d]",
                    e->hitbox, e->other, e->damage, e->victim_hitstatus[0], e->victim_hitstatus[1],
                    e->victim_hitstatus[2], e->victim_hitstatus[3]);
            if (e->has_joint_pos)
                fprintf(o, ",\"hurtbox_joint_pos\":[%.9g,%.9g,%.9g]", e->joint_pos[0], e->joint_pos[1], e->joint_pos[2]);
            fputs("}}", o);
            break;
        case EV_SHIELD:
            fprintf(o, ",\"hitbox\":%d,\"damage\":%d,\"x\":{\"ssb64\":{\"shield_damage\":%d}}", e->hitbox, e->damage,
                    e->shield_damage);
            break;
        case EV_CLANK:
            fprintf(o, ",\"hitbox\":%d,\"victim_hitbox\":%d,\"x\":{\"ssb64\":{\"damage\":%d,\"victim_damage\":%d}}",
                    e->hitbox, e->other, e->damage, e->other_damage);
            break;
        case EV_GRAB:
            fprintf(o, ",\"hitbox\":%d,\"x\":{\"ssb64\":{\"pos\":[%.9g,%.9g,%.9g],\"size\":%.9g}}", e->hitbox, e->box_pos[0],
                    e->box_pos[1], e->box_pos[2], e->box_size);
            break;
        case EV_DAMAGE:
            // A hit's damage is the percent ProcParams added. A standalone launch (throw) is called
            // before the thrown code adds its damage, so it reports the damage argument instead.
            fprintf(o, ",\"damage\":%d", e->damage_kind == DAMAGE_KIND_STANDALONE && e->has_launch
                                             ? e->launch.damage : e->percent_after - e->percent_before);
            if (e->has_launch) fprintf(o, ",\"knockback\":%.9g", e->launch.knockback);
            fprintf(o, ",\"angle\":%d", e->has_launch ? e->launch.angle : e->angle);
            if (e->hitlag >= 0) fprintf(o, ",\"hitlag\":%d", e->hitlag);
            if (e->attacker >= 0 && s_attacker_hitlag[e->attacker] >= 0)
                fprintf(o, ",\"hitlag_attacker\":%d", s_attacker_hitlag[e->attacker]);
            if (e->has_launch)
                fprintf(o, ",\"hitstun\":%d,\"launch\":[%.9g,%.9g]", e->launch.hitstun, e->launch.vel_air[0],
                        e->launch.vel_air[1]);
            fprintf(o, ",\"source\":\"%s\",\"x\":{\"ssb64\":{", e->damage_kind == DAMAGE_KIND_STANDALONE ? "throw" : "hit");
            if (e->damage_kind != DAMAGE_KIND_STANDALONE)
                fprintf(o, "\"knockback_raw\":%.9g,\"knockback_resist\":%.9g,\"damage_kind\":%d,\"status_before\":%d,",
                        e->kb_raw, e->kb_resist, e->damage_kind, e->status_before);
            fprintf(o, "\"element\":%d,\"lr\":%d,\"percent\":%d,\"status\":%d", e->has_launch ? e->launch.element : e->element,
                    e->has_launch ? e->launch.lr : e->lr_in, e->percent_after, e->status_after);
            if (e->has_launch)
                fprintf(o, ",\"launch_ground\":%.9g,\"damage_index\":%d,\"status_replace\":%d,\"launch_damage\":%d,"
                           "\"caller\":\"%08x\"",
                        e->launch.vel_ground, e->launch.index, e->launch.status_replace, e->launch.damage, e->launch.caller);
            fputs("}}", o);
            break;
        case EV_SHIELD_RESOLVE:
            fprintf(o, ",\"damage\":%d,\"hitlag\":%d,\"x\":{\"ssb64\":{\"shield_damage_total\":%d,\"shield_before\":%d,"
                       "\"shield_after\":%d,\"status\":%d}}",
                    e->damage, e->hitlag, e->shield_total, e->shield_before, e->shield_after, e->status_after);
            break;
        case EV_REBOUND:
            fprintf(o, ",\"hitlag\":%d,\"x\":{\"ssb64\":{\"shield_push\":%d,\"rebound\":%.9g,\"status\":%d}}", e->hitlag,
                    e->push, e->rebound, e->status_after);
            break;
        }
        fputc('}', o);
    }
    fputs("]", o);
    if (s_hev_overflow) fputs(",\"events_overflow\":true", o);
}

// The port of a fighter GObj, or -1 when the GObj isn't one of the match's fighters.
static int gobj_fighter_port(uint32_t gobj)
{
    uint32_t bs = mem_r32(SYM_gSCManagerBattleState);
    for (int p = 0; p < MAX_PORTS; p++)
        if (s_fkind[p] >= 0 && gobj && mem_r32(bs + BS_PLAYERS + (uint32_t)p * SCPLAYER_SIZE + SCPLAYER_FIGHTER_GOBJ) == gobj)
            return p;
    return -1;
}

// Every weapon, in the weapon link's order (the order the game runs them), as the top-level
// "items" list (TRACE.md §2.2). SSB64 weapons have no state of their own, so "state" is omitted;
// WPStruct.lifetime is uninitialised for kinds that never set it (the blaster), so it is only in x.
static int dump_item_entry(FILE *o, int n, uint32_t gobj);

static void dump_items(FILE *o)
{
    uint32_t gobj = mem_r32(SYM_gGCCommonLinks + 4 * K_LINK_WEAPON);
    uint32_t igobj = mem_r32(SYM_gGCCommonLinks + 4 * K_LINK_ITEM);
    if (!gobj && !igobj) return;
    fputs(",\"items\":[", o);
    int n = 0;
    for (; gobj && n < MAX_WEAPONS; n++, gobj = mem_r32(gobj + GOBJ_LINK_NEXT)) {
        uint32_t wp = mem_r32(gobj + GOBJ_USER_DATA), dobj = mem_r32(gobj + GOBJ_OBJ), ac = wp + WP_ATTACK_COLL;
        int32_t kind = (int32_t)mem_r32(wp + WP_KIND);
        const char *kname = kind >= 0 && kind < (int32_t)(sizeof k_wp_kind / sizeof *k_wp_kind) ? k_wp_kind[kind] : "";
        fprintf(o, "%s{\"id\":%d,\"kind\":%d,\"kind_name\":\"%s\",\"owner\":%d,", n ? "," : "", wp_id(gobj), kind, kname,
                wp_port(wp));
        write_f3(o, "pos", dobj + DOBJ_TRANSLATE);
        fputc(',', o);
        write_f3(o, "vel", wp + WP_VEL_AIR);
        fprintf(o, ",\"facing\":%d,\"ground\":%s,\"hitlag\":%d,\"hitboxes\":[", (int32_t)mem_r32(wp + WP_LR),
                mem_r32(wp + WP_GA) == 0 ? "true" : "false", bits8(wp + WP_IS_HITLAG_WEAPON_BYTE, WP_IS_HITLAG_WEAPON_MASK));
        int32_t state = (int32_t)mem_r32(ac + WPATK_STATE), count = (int32_t)mem_r32(ac + WPATK_ATTACK_COUNT);
        for (int32_t i = 0; state != K_ATTACK_STATE_OFF && i < count && i < 2; i++) {
            uint32_t ap = ac + WPATK_ATTACK_POS + (uint32_t)i * WPATKPOS_SIZE;
            fprintf(o, "%s{\"id\":%d,\"group\":0,", i ? "," : "", i);
            write_f3(o, "pos", ap + WPATKPOS_CURR);
            fputc(',', o);
            write_f3(o, "pos_prev", ap + WPATKPOS_PREV);
            fprintf(o, ",\"size\":%.9g,\"damage\":%d,\"angle\":%d,\"kbg\":%u,\"bkb\":%u,\"wkb\":%u,\"element\":%d,"
                       "\"shield_damage\":%d,\"hit\":[",
                    mem_rf32(ac + WPATK_SIZE_F), wp_staled_damage(wp), (int32_t)mem_r32(ac + WPATK_ANGLE),
                    mem_r32(ac + WPATK_KB_SCALE), mem_r32(ac + WPATK_KB_BASE), mem_r32(ac + WPATK_KB_WEIGHT),
                    (int32_t)mem_r32(ac + WPATK_ELEMENT), (int32_t)mem_r32(ac + WPATK_SHIELD_DAMAGE));
            int nh = 0;
            for (uint32_t r = 0; r < FTATK_RECORDS_NUM; r++) {
                uint32_t rec = ac + WPATK_RECORDS + r * GMATKREC_SIZE, vg = mem_r32(rec + GMATKREC_VICTIM_GOBJ);
                int vp = gobj_fighter_port(vg);
                uint32_t fl = rec + GMATKREC_FLAGS;
                if (vp < 0 || (!bits8(fl + GMHITFLAGS_HURT_BYTE, GMHITFLAGS_HURT_MASK) &&
                               !bits8(fl + GMHITFLAGS_SHIELD_BYTE, GMHITFLAGS_SHIELD_MASK)))
                    continue;
                fprintf(o, "%s%d", nh++ ? "," : "", vp);
            }
            fprintf(o, "],\"x\":{\"ssb64\":{\"state\":%d,", state);
            write_f3(o, "offset", ac + WPATK_OFFSETS + (uint32_t)i * 12);
            fputs("}}}", o);
        }
        fprintf(o, "],\"x\":{\"ssb64\":{\"damage\":%d,\"stale\":%.9g,\"priority\":%d,\"interact_mask\":%u,"
                   "\"can\":{\"setoff\":%d,\"rehit_fighter\":%d,\"hop\":%d,\"reflect\":%d,\"absorb\":%d,\"shield\":%d},"
                   "\"motion_attack_id\":%u,\"motion_count\":%u,\"group_id\":%u,\"lifetime\":%d,\"vel_ground\":%.9g,"
                   "\"floor_line\":%d,",
                (int32_t)mem_r32(ac + WPATK_DAMAGE), mem_rf32(ac + WPATK_STALE), (int32_t)mem_r32(ac + WPATK_PRIORITY),
                mem_r8(ac + WPATK_INTERACT_MASK), bits8(ac + WPATK_CAN_SETOFF_BYTE, WPATK_CAN_SETOFF_MASK),
                bits8(ac + WPATK_CAN_REHIT_FIGHTER_BYTE, WPATK_CAN_REHIT_FIGHTER_MASK),
                bits8(ac + WPATK_CAN_HOP_BYTE, WPATK_CAN_HOP_MASK), bits8(ac + WPATK_CAN_REFLECT_BYTE, WPATK_CAN_REFLECT_MASK),
                bits8(ac + WPATK_CAN_ABSORB_BYTE, WPATK_CAN_ABSORB_MASK),
                bits8(ac + WPATK_CAN_SHIELD_BYTE, WPATK_CAN_SHIELD_MASK),
                (unsigned)((mem_r8(ac + WPATK_MOTION_ATTACK_ID_BYTE) & WPATK_MOTION_ATTACK_ID_MASK) >> 1),
                mem_r16(ac + WPATK_MOTION_COUNT), mem_r32(wp + WP_GROUP_ID), (int32_t)mem_r32(wp + WP_LIFETIME),
                mem_rf32(wp + WP_VEL_GROUND), (int32_t)mem_r32(wp + WP_FLOOR_LINE_ID));
        write_f3(o, "rotate", dobj + DOBJ_ROTATE);
        fputc(',', o);
        write_f3(o, "scale", dobj + DOBJ_SCALE);
        fprintf(o, ",\"attack_state\":%d,\"records\":[", state);
        int nr = 0;
        for (uint32_t r = 0; r < FTATK_RECORDS_NUM; r++) {
            uint32_t rec = ac + WPATK_RECORDS + r * GMATKREC_SIZE, vg = mem_r32(rec + GMATKREC_VICTIM_GOBJ);
            if (!vg) continue;
            int vp = gobj_fighter_port(vg);
            fprintf(o, "%s{", nr++ ? "," : "");
            if (vp >= 0) fprintf(o, "\"victim\":%d", vp);
            else fprintf(o, "\"victim_item\":%d", wp_id(vg));
            fprintf(o, ",\"flags\":%u}", mem_r32(rec + GMATKREC_FLAGS));
        }
        fputs("]}}}", o);
    }
    // the items the fighters make (Ness's PK Fire pillar, Link's bomb; other kinds are left out), after the weapons
    for (; igobj && n < MAX_WEAPONS; igobj = mem_r32(igobj + GOBJ_LINK_NEXT))
        n += dump_item_entry(o, n, igobj);
    fputc(']', o);
}

// nITKind's trace names (src/it/itdef.h), the common items and the fighters' (the stage's and the Pokemon are left out)
static const char *const kItemNames[] = { "box", "taru", "capsule", "egg", "tomato", "heart", "star", "sword", "bat", "harisen",
                                          "starrod", "lgun", "fflower", "hammer", "msbomb", "bombhei", "nbumper", "gshell", "rshell",
                                          "mball", "pk_fire_pillar", "link_bomb" };

// One item as a weapon-shaped record (probes/TRACE.md §2.2): kind = 0x20 + nITKind, its trace id from the
// same serial as the weapons (the engine numbers its articles the same way).
static int dump_item_entry(FILE *o, int n, uint32_t gobj)
{
    uint32_t ip = mem_r32(gobj + GOBJ_USER_DATA), dobj = mem_r32(gobj + GOBJ_OBJ), ac = ip + IT_ATTACK_COLL;
    int32_t ikind = (int32_t)mem_r32(ip + IT_KIND);
    if (ikind < 0 || ikind > K_ITKIND_LINK_BOMB) return 0;
    // a held item's GObj is a holder DObj over the item's own (itMainSetFighterHold): the item's is its child
    if (bits8(ip + IT_IS_HOLD_BYTE, IT_IS_HOLD_MASK) && ikind != K_ITKIND_LINK_BOMB && ikind != K_ITKIND_NESS_PKFIRE)
        dobj = mem_r32(dobj + DOBJ_CHILD) ? mem_r32(dobj + DOBJ_CHILD) : dobj;
    fprintf(o, "%s{\"id\":%d,\"kind\":%d,\"kind_name\":\"%s\",\"owner\":%d,", n ? "," : "", wp_id(gobj), 0x20 + ikind,
            kItemNames[ikind], mem_r8(ip + IT_PLAYER) < K_PLAYERS_MAX ? (int)mem_r8(ip + IT_PLAYER) : -1);
    write_f3(o, "pos", dobj + DOBJ_TRANSLATE);
    fputc(',', o);
    write_f3(o, "vel", ip + IT_VEL_AIR);
    fprintf(o, ",\"facing\":%d,\"ground\":%s,\"hitlag\":%d,\"hitboxes\":[", (int32_t)mem_r32(ip + IT_LR),
            mem_r32(ip + IT_GA) == 0 ? "true" : "false", mem_r32(ip + IT_HITLAG_TICS) != 0);
    int32_t state = (int32_t)mem_r32(ac + ITATK_STATE), count = (int32_t)mem_r32(ac + ITATK_ATTACK_COUNT);
    int32_t damage = (int32_t)((float)(int32_t)mem_r32(ac + ITATK_DAMAGE) * mem_rf32(ac + ITATK_STALE) + 0.999F);
    for (int32_t i = 0; state != K_ATTACK_STATE_OFF && i < count && i < 2; i++) {
        uint32_t ap = ac + ITATK_ATTACK_POS + (uint32_t)i * ITATKPOS_SIZE;
        fprintf(o, "%s{\"id\":%d,\"group\":0,", i ? "," : "", i);
        write_f3(o, "pos", ap + ITATKPOS_CURR);
        fputc(',', o);
        write_f3(o, "pos_prev", ap + ITATKPOS_PREV);
        fprintf(o, ",\"size\":%.9g,\"damage\":%d,\"angle\":%d,\"kbg\":%u,\"bkb\":%u,\"wkb\":%u,\"element\":%d,"
                   "\"shield_damage\":%d,\"hit\":[",
                mem_rf32(ac + ITATK_SIZE_F), damage, (int32_t)mem_r32(ac + ITATK_ANGLE), mem_r32(ac + ITATK_KB_SCALE),
                mem_r32(ac + ITATK_KB_BASE), mem_r32(ac + ITATK_KB_WEIGHT), (int32_t)mem_r32(ac + ITATK_ELEMENT),
                (int32_t)mem_r32(ac + ITATK_SHIELD_DAMAGE));
        int nh = 0;
        for (uint32_t r = 0; r < FTATK_RECORDS_NUM; r++) {
            uint32_t rec = ac + ITATK_RECORDS + r * GMATKREC_SIZE, vg = mem_r32(rec + GMATKREC_VICTIM_GOBJ);
            int vp = gobj_fighter_port(vg);
            uint32_t fl = rec + GMATKREC_FLAGS;
            if (vp < 0 || (!bits8(fl + GMHITFLAGS_HURT_BYTE, GMHITFLAGS_HURT_MASK) &&
                           !bits8(fl + GMHITFLAGS_SHIELD_BYTE, GMHITFLAGS_SHIELD_MASK)))
                continue;
            fprintf(o, "%s%d", nh++ ? "," : "", vp);
        }
        fprintf(o, "],\"x\":{\"ssb64\":{\"state\":%d,", state);
        write_f3(o, "offset", ac + ITATK_OFFSETS + (uint32_t)i * 12);
        fputs("}}}", o);
    }
    fprintf(o, "],\"x\":{\"ssb64\":{\"damage\":%d,\"stale\":%.9g,\"priority\":%d,\"interact_mask\":%u,"
               "\"can\":{\"setoff\":%d,\"rehit_fighter\":%d,\"hop\":%d,\"reflect\":%d,\"absorb\":0,\"shield\":%d},"
               "\"motion_attack_id\":%u,\"motion_count\":%u,\"group_id\":0,\"lifetime\":%d,\"vel_ground\":%.9g,"
               "\"floor_line\":%d,",
            (int32_t)mem_r32(ac + ITATK_DAMAGE), mem_rf32(ac + ITATK_STALE), (int32_t)mem_r32(ac + ITATK_PRIORITY),
            mem_r8(ac + ITATK_INTERACT_MASK), bits8(ac + ITATK_CAN_SETOFF_BYTE, ITATK_CAN_SETOFF_MASK),
            bits8(ac + ITATK_CAN_REHIT_FIGHTER_BYTE, ITATK_CAN_REHIT_FIGHTER_MASK),
            bits8(ac + ITATK_CAN_HOP_BYTE, ITATK_CAN_HOP_MASK), bits8(ac + ITATK_CAN_REFLECT_BYTE, ITATK_CAN_REFLECT_MASK),
            bits8(ac + ITATK_CAN_SHIELD_BYTE, ITATK_CAN_SHIELD_MASK),
            (mem_r32(ac + ITATK_MOTION_ATTACK_ID_WORD) >> ITATK_MOTION_ATTACK_ID_SHIFT) & ITATK_MOTION_ATTACK_ID_WMASK,
            mem_r16(ac + ITATK_MOTION_COUNT), (int32_t)mem_r32(ip + IT_LIFETIME), mem_rf32(ip + IT_VEL_GROUND),
            (int32_t)mem_r32(ip + IT_FLOOR_LINE_ID));
    fprintf(o, "\"percent\":%d,\"multi\":%u,\"pickup\":%d,\"hold\":%d,\"landed\":%d,\"thrown\":%d,\"hitstatus\":%d,"
               "\"proc_update\":\"%08x\",\"proc_map\":\"%08x\",",
            (int32_t)mem_r32(ip + IT_PERCENT_DAMAGE), mem_r16(ip + IT_MULTI), bits8(ip + IT_IS_ALLOW_PICKUP_BYTE, IT_IS_ALLOW_PICKUP_MASK),
            bits8(ip + IT_IS_HOLD_BYTE, IT_IS_HOLD_MASK), (mem_r8(ip + IT_TIMES_LANDED_BYTE) & IT_TIMES_LANDED_MASK) >> 4,
            (mem_r8(ip + IT_TIMES_THROWN_BYTE) & IT_TIMES_THROWN_MASK) >> 1,
            (int32_t)mem_r32(ip + IT_DAMAGE_COLL + ITDMG_HITSTATUS), mem_r32(ip + IT_PROC_UPDATE), mem_r32(ip + IT_PROC_MAP));
    write_f3(o, "rotate", dobj + DOBJ_ROTATE);
    fputc(',', o);
    write_f3(o, "scale", dobj + DOBJ_SCALE);
    fprintf(o, ",\"attack_state\":%d,\"records\":[", state);
    int nr = 0;
    for (uint32_t r = 0; r < FTATK_RECORDS_NUM; r++) {
        uint32_t rec = ac + ITATK_RECORDS + r * GMATKREC_SIZE, vg = mem_r32(rec + GMATKREC_VICTIM_GOBJ);
        if (!vg) continue;
        int vp = gobj_fighter_port(vg);
        fprintf(o, "%s{", nr++ ? "," : "");
        if (vp >= 0) fprintf(o, "\"victim\":%d", vp);
        else fprintf(o, "\"victim_item\":%d", wp_id(vg));
        fprintf(o, ",\"flags\":%u}", mem_r32(rec + GMATKREC_FLAGS));
    }
    fputs("]}}}", o);
    return 1;
}

// The battle camera (TRACE.md §2.4): gGMCameraGObj's CObj as gmCameraDefaultFuncCamera left it (eye, at,
// up, the perspective, the viewport's scale and translation in quarter pixels: the 300x220 picture
// centred in the 320x240 frame).
static void dump_camera(FILE *o)
{
    uint32_t gobj = mem_r32(SYM_gGMCameraGObj);
    uint32_t cobj = gobj ? mem_r32(gobj + GOBJ_OBJ) : 0;
    if (!cobj) return;
    fputs(",\"camera\":{", o);
    write_f3(o, "eye", cobj + COBJ_EYE);
    fputc(',', o);
    write_f3(o, "interest", cobj + COBJ_AT);
    fprintf(o, ",\"fov\":%.9g,\"x\":{\"ssb64\":{", mem_rf32(cobj + COBJ_PERSP_FOVY));
    write_f3(o, "up", cobj + COBJ_UP);
    fprintf(o, ",\"aspect\":%.9g,\"near\":%.9g,\"far\":%.9g,\"viewport\":[%d,%d,%d,%d]}}}",
            mem_rf32(cobj + COBJ_PERSP_ASPECT), mem_rf32(cobj + COBJ_PERSP_NEAR), mem_rf32(cobj + COBJ_PERSP_FAR),
            (int16_t)mem_r16(cobj + COBJ_VIEWPORT), (int16_t)mem_r16(cobj + COBJ_VIEWPORT + 2),
            (int16_t)mem_r16(cobj + COBJ_VIEWPORT + 8), (int16_t)mem_r16(cobj + COBJ_VIEWPORT + 10));
}

static void dump_state(probe_ctx *ctx, long tick)
{
    FILE *o = ctx->out;
    uint32_t bs = mem_r32(SYM_gSCManagerBattleState);
    fprintf(o, "{\"tick\":%ld,\"game\":\"ssb64\",\"rng\":[", tick);
    for (int i = 0; i < s_nrng; i++)
    {
        fprintf(o, "%s{\"site\":\"%08x\",\"value\":%u", i ? "," : "", s_rng[i].site, s_rng[i].value);
        if (s_rng[i].is_float) fputs(",\"fn\":\"float\"", o);
        if (s_rng[i].range) fprintf(o, ",\"fn\":\"int_range\",\"range\":%d", s_rng[i].range);
        fputc('}', o);
    }
    if (getenv("SSB64_PROBE_SFX")) {
        fputs("],\"sfx\":[", o);
        for (int i = 0; i < s_nsfx; i++) {
            if (s_sfx[i].kind == 2) fprintf(o, "%s{\"type\":\"stop\",\"site\":\"%08x\"}", i ? "," : "", s_sfx[i].site);
            else
                fprintf(o, "%s{\"type\":\"play\",\"id\":%u,\"site\":\"%08x\"%s}", i ? "," : "", s_sfx[i].id, s_sfx[i].site,
                        s_sfx[i].kind ? ",\"positional\":true" : "");
        }
    }
    s_nsfx = 0;
    fprintf(o, "]%s,\"rng_seed\":%u,\"game_status\":%u,\"time_passed\":%u",
            s_rng_overflow ? ",\"rng_overflow\":true" : "", mem_r32(SYM_sSYUtilsRandomSeed),
            mem_r8(bs + BS_GAME_STATUS), mem_r32(bs + BS_TIME_PASSED));
    // The match-wide move-instance counter (staleness; ref: ftparam.c ftParamGetMotionCount), so the
    // engine can start from the game's value.
    fprintf(o, ",\"x\":{\"ssb64\":{\"motion_count\":%u", mem_r16(SYM_gFTManagerMotionCount));
    // the random item spawner's wait (gITManagerAppearActor.spawn_wait; it only counts with items on)
    if (s_items_on) fprintf(o, ",\"item_wait\":%u,\"item_rate\":%u,\"item_toggles\":%u", mem_r32(SYM_gITManagerAppearActor + ITAPPEAR_SPAWN_WAIT),
                            mem_r8(bs + BS_ITEM_APPEARANCE_RATE), mem_r32(bs + BS_ITEM_TOGGLES));
    fputs("}}", o);
    dump_camera(o);
    dump_events(o);
    dump_items(o);
    fputs(",\"fighters\":[", o);
    s_nrng = s_rng_overflow = 0;
    s_nhev = s_hev_overflow = 0;
    for (int p = 0; p < MAX_PORTS; p++) s_attacker_hitlag[p] = -1;

    int first = 1;
    for (int p = 0; p < MAX_PORTS; p++) {
        uint32_t gobj = mem_r32(bs + BS_PLAYERS + (uint32_t)p * SCPLAYER_SIZE + SCPLAYER_FIGHTER_GOBJ);
        if (s_fkind[p] < 0 || gobj == 0) continue;
        uint32_t fp = mem_r32(gobj + GOBJ_USER_DATA);
        uint32_t topn = mem_r32(gobj + GOBJ_OBJ);
        int32_t status = (int32_t)mem_r32(fp + FT_STATUS_ID);
        int hitstun = (mem_r8(fp + FT_IS_HITSTUN_BYTE) & FT_IS_HITSTUN_MASK) ? (int32_t)mem_r32(fp + FT_HITSTUN_TICS) : 0;
        uint32_t mc = fp + FT_MAP_COLL;
        float width = mem_rf32(mc + MPOBJCOLL_WIDTH);

        fprintf(o, "%s{\"port\":%d,\"char\":%d,\"state\":%d,\"state_name\":\"%s\",\"state_frame\":%u,",
                first ? "" : ",", p, (int32_t)mem_r32(fp + FT_FKIND), status, status_name(status),
                mem_r32(fp + FT_STATUS_TOTAL_TICS));
        fprintf(o, "\"anim_frame\":%.9g,\"anim_rate\":%.9g,", mem_rf32(gobj + GOBJ_ANIM_FRAME),
                mem_rf32(topn + DOBJ_ANIM_SPEED));
        write_f3(o, "pos", topn + DOBJ_TRANSLATE);
        fprintf(o, ",\"facing\":%d,\"ground\":%s,\"vel\":{", (int32_t)mem_r32(fp + FT_LR),
                mem_r32(fp + FT_GA) == 0 ? "true" : "false");
        write_f3(o, "air", fp + FT_VEL_AIR);
        fputc(',', o);
        write_f3(o, "damage_air", fp + FT_VEL_DAMAGE_AIR);
        fputc(',', o);
        write_f3(o, "ground", fp + FT_VEL_GROUND);
        fprintf(o, ",\"damage_ground\":%.9g,\"jostle\":[%.9g,%.9g]},", mem_rf32(fp + FT_VEL_DAMAGE_GROUND),
                mem_rf32(fp + FT_VEL_JOSTLE_X), mem_rf32(fp + FT_VEL_JOSTLE_Z));
        fprintf(o, "\"jumps_used\":%u,\"percent\":%d,\"hitlag\":%u,\"hitstun\":%d,\"stick\":[%d,%d],\"buttons\":%u,",
                mem_r8(fp + FT_JUMPS_USED), (int32_t)mem_r32(fp + FT_PERCENT_DAMAGE), mem_r32(fp + FT_HITLAG_TICS),
                hitstun, (int8_t)mem_r8(fp + FT_PL_STICK_RANGE), (int8_t)mem_r8(fp + FT_PL_STICK_RANGE + 1),
                mem_r16(fp + FT_PL_BUTTON_HOLD));
        // SSB64's diamond is fixed per character (ssb64.md §G.1): top/center/bottom heights and a
        // half-width, relative to the fighter's position.
        fprintf(o, "\"ecb\":{\"top\":%.9g,\"bottom\":%.9g,\"left\":%.9g,\"right\":%.9g},",
                mem_rf32(mc + MPOBJCOLL_TOP), mem_rf32(mc + MPOBJCOLL_BOTTOM), -width, width);
        dump_hits(o, p, fp);
        fprintf(o, "\"x\":{\"ecb_center\":%.9g,\"floor_line\":%d,\"fastfall\":%s,\"weight\":%.9g}}",
                mem_rf32(mc + MPOBJCOLL_CENTER), (int32_t)mem_r32(fp + FT_FLOOR_LINE_ID),
                (mem_r8(fp + FT_IS_FASTFALL_BYTE) & FT_IS_FASTFALL_MASK) ? "true" : "false",
                mem_rf32(mem_r32(fp + FT_ATTR) + FTATTR_WEIGHT));
        first = 0;
    }
    fputs("]}\n", o);
}

static void apply_percent(long tick)
{
    uint32_t bs = mem_r32(SYM_gSCManagerBattleState);
    while (s_next_percent < s_npercent && s_percent[s_next_percent].tick <= tick) {
        int p = s_percent[s_next_percent].port;
        int32_t v = s_percent[s_next_percent].value;
        s_next_percent++;
        uint32_t pl = bs + BS_PLAYERS + (uint32_t)p * SCPLAYER_SIZE;
        uint32_t gobj = mem_r32(pl + SCPLAYER_FIGHTER_GOBJ);
        if (s_fkind[p] < 0 || !gobj) continue;
        // ftParamUpdateDamage keeps the HUD copy (stock_damage_all) equal to percent_damage.
        mem_w32(mem_r32(gobj + GOBJ_USER_DATA) + FT_PERCENT_DAMAGE, (uint32_t)v);
        mem_w32(pl + SCPLAYER_STOCK_DAMAGE_ALL, (uint32_t)v);
    }
}

static void apply_inputs(long tick)
{
    apply_percent(tick);
    while (s_next_event < s_nevents && s_events[s_next_event].tick <= tick) {
        input_event *e = &s_events[s_next_event++];
        s_held[e->port].buttons = e->buttons;
        s_held[e->port].sx = e->sx;
        s_held[e->port].sy = e->sy;
    }
    for (int p = 0; p < MAX_PORTS; p++) {
        uint32_t c = SYM_gSYControllerDevices + (uint32_t)p * SYCONTROLLER_SIZE;
        mem_w16(c + SYCONTROLLER_BUTTON_HOLD, s_held[p].buttons);
        mem_w8(c + SYCONTROLLER_STICK_RANGE, (uint8_t)s_held[p].sx);
        mem_w8(c + SYCONTROLLER_STICK_RANGE + 1, (uint8_t)s_held[p].sy);
    }
}

static void record_rng(uint32_t pc)
{
    // Entry of the draw function: the seed has not been stepped yet.
    uint32_t seed = mem_r32(SYM_sSYUtilsRandomSeed);
    uint32_t step = seed * 214013u + 2531011u;
    if (s_nrng == MAX_RNG_PER_TICK) {
        s_rng_overflow = 1;
        return;
    }
    uint32_t site = cpu_gpr(31) - 8; // $ra points past the jal and its delay slot
    int in_range = (site >= SYM_syUtilsRandIntRange && site < SYM_syUtilsRandIntRange + 0x40);
    s_rng[s_nrng].site = in_range ? s_intrange_site : site;
    s_rng[s_nrng].range = in_range ? s_intrange_range : 0;
    s_rng[s_nrng].value = (step >> 16) & 0xFFFF;
    s_rng[s_nrng].is_float = (pc == SYM_syUtilsRandFloat);
    s_nrng++;
}



static hit_event *new_event(int type)
{
    if (s_tick < 0) return NULL;
    if (s_nhev == MAX_HIT_EVENTS) { s_hev_overflow = 1; return NULL; }
    hit_event *e = &s_hev[s_nhev++];
    memset(e, 0, sizeof *e);
    e->type = type;
    e->attacker = e->victim = e->hitbox = e->other = -1;
    e->attacker_item = e->victim_item = -1;
    e->hitlag = -1;
    return e;
}

static int coll_index(uint32_t coll, uint32_t base, uint32_t size) { return (int)((coll - base) / size); }

// Returns 1 if pc was a hit hook.
static int on_hit_hook(uint32_t pc)
{
    hit_event *e;
    uint32_t a0 = cpu_gpr(4), a1 = cpu_gpr(5), a2 = cpu_gpr(6), a3 = cpu_gpr(7), sp = cpu_gpr(29);
    switch (pc) {
    case SYM_ftMainUpdateDamageStatFighter:   // (attacker_fp, attack_coll, victim_fp, damage_coll, ...)
        if ((e = new_event(EV_HIT))) {
            e->attacker = fp_port(a0);
            e->victim = fp_port(a2);
            e->hitbox = coll_index(a1, a0 + FT_ATTACK_COLLS, FTATK_SIZE);
            e->other = coll_index(a3, a2 + FT_DAMAGE_COLLS, FTDMG_SIZE);
            e->damage = (int32_t)mem_r32(a1 + FTATK_DAMAGE);
            e->victim_hitstatus[0] = (int32_t)mem_r32(a2 + FT_HITSTATUS);
            e->victim_hitstatus[1] = (int32_t)mem_r32(a2 + FT_STAR_HITSTATUS);
            e->victim_hitstatus[2] = (int32_t)mem_r32(a2 + FT_SPECIAL_HITSTATUS);
            e->victim_hitstatus[3] = (int32_t)mem_r32(a3 + FTDMG_HITSTATUS);
            // gmCollisionCheckFighterAttackDamageCollide has just computed this joint's world matrix.
            uint32_t joint = mem_r32(a3 + FTDMG_JOINT), parts = joint ? mem_r32(joint + DOBJ_USER_DATA) : 0;
            if (parts && mem_r8(parts + FTPARTS_MTX_VALID)) {
                e->has_joint_pos = 1;
                for (int k = 0; k < 3; k++)
                    e->joint_pos[k] = mem_rf32(parts + FTPARTS_MTX_TRANSLATE + 0x30 + 4u * (uint32_t)k);
            }
        }
        return 1;
    case SYM_ftMainUpdateShieldStatFighter:   // (attacker_fp, attack_coll, victim_fp, ...)
        if ((e = new_event(EV_SHIELD))) {
            e->attacker = fp_port(a0);
            e->victim = fp_port(a2);
            e->hitbox = coll_index(a1, a0 + FT_ATTACK_COLLS, FTATK_SIZE);
            e->damage = (int32_t)mem_r32(a1 + FTATK_DAMAGE);
            e->shield_damage = (int32_t)mem_r32(a1 + FTATK_SHIELD_DAMAGE);
        }
        return 1;
    case SYM_ftMainUpdateAttackStatFighter:   // (other_fp, other_hit, this_fp, this_hit, ...)
        if ((e = new_event(EV_CLANK))) {
            e->attacker = fp_port(a2);
            e->victim = fp_port(a0);
            e->hitbox = coll_index(a3, a2 + FT_ATTACK_COLLS, FTATK_SIZE);
            e->other = coll_index(a1, a0 + FT_ATTACK_COLLS, FTATK_SIZE);
            e->damage = (int32_t)mem_r32(a3 + FTATK_DAMAGE);
            e->other_damage = (int32_t)mem_r32(a1 + FTATK_DAMAGE);
        }
        return 1;
    // Items (the fighters' PK Fire pillar): numbered with the weapons, their contacts like a weapon's.
    case SYM_itManagerMakeItem_RET0:          // returns the item's GObj, or NULL
        // the common items and the fighters' (nITKind 0 .. LinkBomb) take the serial; the stage's and the Pokemon don't
        if (cpu_gpr(2) && (uint32_t)mem_r32(mem_r32(cpu_gpr(2) + GOBJ_USER_DATA) + IT_KIND) <= K_ITKIND_LINK_BOMB)
            wp_register(cpu_gpr(2));
        return 1;
    case SYM_ftMainUpdateDamageStatItem:      // (ip, it_attack_coll, attack_id, fp, damage_coll, item_gobj, fighter_gobj)
        if ((e = new_event(EV_HIT))) {
            uint32_t dc = mem_r32(sp + 0x10);
            e->attacker = mem_r8(a0 + IT_PLAYER) < K_PLAYERS_MAX ? (int)mem_r8(a0 + IT_PLAYER) : -1;
            e->attacker_item = wp_id(mem_r32(a0 + IT_ITEM_GOBJ));
            e->victim = fp_port(a3);
            e->hitbox = (int)a2;
            e->other = coll_index(dc, a3 + FT_DAMAGE_COLLS, FTDMG_SIZE);
            e->damage = (int32_t)((float)(int32_t)mem_r32(a1 + ITATK_DAMAGE) * mem_rf32(a1 + ITATK_STALE) + 0.999F);
            e->victim_hitstatus[0] = (int32_t)mem_r32(a3 + FT_HITSTATUS);
            e->victim_hitstatus[1] = (int32_t)mem_r32(a3 + FT_STAR_HITSTATUS);
            e->victim_hitstatus[2] = (int32_t)mem_r32(a3 + FT_SPECIAL_HITSTATUS);
            e->victim_hitstatus[3] = (int32_t)mem_r32(dc + FTDMG_HITSTATUS);
        }
        return 1;
    case SYM_ftMainUpdateShieldStatItem:      // (ip, it_attack_coll, attack_id, fp, ...)
        if ((e = new_event(EV_SHIELD))) {
            e->attacker = mem_r8(a0 + IT_PLAYER) < K_PLAYERS_MAX ? (int)mem_r8(a0 + IT_PLAYER) : -1;
            e->attacker_item = wp_id(mem_r32(a0 + IT_ITEM_GOBJ));
            e->victim = fp_port(a3);
            e->hitbox = (int)a2;
            e->damage = (int32_t)((float)(int32_t)mem_r32(a1 + ITATK_DAMAGE) * mem_rf32(a1 + ITATK_STALE) + 0.999F);
            e->shield_damage = (int32_t)mem_r32(a1 + ITATK_SHIELD_DAMAGE);
        }
        return 1;
    case SYM_ftMainUpdateReflectorStatItem:   // (ip, it_attack_coll, fp, fighter_gobj): before the owner swap
        if ((e = new_event(EV_REFLECT))) {
            uint32_t spc = mem_r32(a2 + FT_SPECIAL_COLL);
            e->attacker = mem_r8(a0 + IT_PLAYER) < K_PLAYERS_MAX ? (int)mem_r8(a0 + IT_PLAYER) : -1;
            e->attacker_item = wp_id(mem_r32(a0 + IT_ITEM_GOBJ));
            e->victim = fp_port(a2);
            e->damage = (int32_t)((float)(int32_t)mem_r32(a1 + ITATK_DAMAGE) * mem_rf32(a1 + ITATK_STALE) + 0.999F);
            e->damage_resist = spc ? (int32_t)mem_r32(spc + FTSPC_DAMAGE_RESIST) : -1;
        }
        return 1;
    // Weapons (TRACE.md §2.2): the attacker is the weapon's owning port, attacker_item its id.
    case SYM_wpManagerMakeWeapon_RET0:        // returns the weapon's GObj, or NULL
        if (cpu_gpr(2)) wp_register(cpu_gpr(2));
        return 1;
    case SYM_ftMainUpdateDamageStatWeapon:    // (wp, wp_attack_coll, wp_attack_id, fp, damage_coll, weapon_gobj, ...)
        if ((e = new_event(EV_HIT))) {
            uint32_t dc = mem_r32(sp + 0x10);
            e->attacker = wp_port(a0);
            e->attacker_item = wp_id(mem_r32(a0 + WP_WEAPON_GOBJ));
            e->victim = fp_port(a3);
            e->hitbox = (int)a2;
            e->other = coll_index(dc, a3 + FT_DAMAGE_COLLS, FTDMG_SIZE);
            e->damage = wp_staled_damage(a0);
            e->victim_hitstatus[0] = (int32_t)mem_r32(a3 + FT_HITSTATUS);
            e->victim_hitstatus[1] = (int32_t)mem_r32(a3 + FT_STAR_HITSTATUS);
            e->victim_hitstatus[2] = (int32_t)mem_r32(a3 + FT_SPECIAL_HITSTATUS);
            e->victim_hitstatus[3] = (int32_t)mem_r32(dc + FTDMG_HITSTATUS);
        }
        return 1;
    case SYM_ftMainUpdateShieldStatWeapon:    // (wp, wp_attack_coll, attack_id, fp, ...)
        if ((e = new_event(EV_SHIELD))) {
            e->attacker = wp_port(a0);
            e->attacker_item = wp_id(mem_r32(a0 + WP_WEAPON_GOBJ));
            e->victim = fp_port(a3);
            e->hitbox = (int)a2;
            e->damage = wp_staled_damage(a0);
            e->shield_damage = (int32_t)mem_r32(a1 + WPATK_SHIELD_DAMAGE);
        }
        return 1;
    case SYM_ftMainUpdateReflectorStatWeapon: // (wp, wp_attack_coll, fp, fighter_gobj): before the owner swap
    case SYM_ftMainUpdateAbsorbStatWeapon:
        if ((e = new_event(pc == SYM_ftMainUpdateAbsorbStatWeapon ? EV_ABSORB : EV_REFLECT))) {
            uint32_t spc = mem_r32(a2 + FT_SPECIAL_COLL);
            e->attacker = wp_port(a0);
            e->attacker_item = wp_id(mem_r32(a0 + WP_WEAPON_GOBJ));
            e->victim = fp_port(a2);
            e->damage = wp_staled_damage(a0);
            e->damage_resist = spc ? (int32_t)mem_r32(spc + FTSPC_DAMAGE_RESIST) : -1;
        }
        return 1;
    case SYM_ftMainUpdateAttackStatWeapon:    // (wp, wp_attack_coll, index, fp, ft_attack_coll, ...): a clank
        if ((e = new_event(EV_CLANK))) {
            uint32_t fc = mem_r32(sp + 0x10);
            e->attacker = wp_port(a0);
            e->attacker_item = wp_id(mem_r32(a0 + WP_WEAPON_GOBJ));
            e->hitbox = (int)a2;
            e->victim = fp_port(a3);
            e->other = coll_index(fc, a3 + FT_ATTACK_COLLS, FTATK_SIZE);
            e->damage = wp_staled_damage(a0);
            e->other_damage = (int32_t)mem_r32(fc + FTATK_DAMAGE);
        }
        return 1;
    case SYM_wpProcessUpdateAttackStatWeapon: // (this_wp, this_coll, this_id, victim_wp, victim_coll, victim_id, ...)
        if ((e = new_event(EV_CLANK))) {
            e->attacker = wp_port(a0);
            e->attacker_item = wp_id(mem_r32(a0 + WP_WEAPON_GOBJ));
            e->hitbox = (int)a2;
            e->victim = wp_port(a3);
            e->victim_item = wp_id(mem_r32(a3 + WP_WEAPON_GOBJ));
            e->other = (int)mem_r32(sp + 0x14);
            e->damage = wp_staled_damage(a0);
            e->other_damage = wp_staled_damage(a3);
        }
        return 1;
    case SYM_ftMainUpdateCatchStatFighter:    // (attacker_fp, attack_coll, victim_fp, ...)
        if ((e = new_event(EV_GRAB))) {
            e->attacker = fp_port(a0);
            e->victim = fp_port(a2);
            e->hitbox = coll_index(a1, a0 + FT_ATTACK_COLLS, FTATK_SIZE);
            for (int k = 0; k < 3; k++) e->box_pos[k] = mem_rf32(a1 + FTATK_POS_CURR + 4u * (uint32_t)k);
            e->box_size = mem_rf32(a1 + FTATK_SIZE_F);
        }
        return 1;
    case SYM_ftMainProcParams: {              // (fighter_gobj): snapshot what this tick left pending
        uint32_t fp = mem_r32(a0 + GOBJ_USER_DATA);
        s_pp_fp = fp;
        s_pp_event = -1;
        memset(&s_pp, 0, sizeof s_pp);
        s_pp.fp = fp;
        s_pp.attack_damage = (int32_t)mem_r32(fp + FT_ATTACK_DAMAGE);
        s_pp.push = (int32_t)mem_r32(fp + FT_ATTACK_SHIELD_PUSH);
        s_pp.rebound = mem_rf32(fp + FT_ATTACK_REBOUND);
        s_pp.shield_before = (int32_t)mem_r32(fp + FT_SHIELD_HEALTH);
        s_pp.shield_damage = (int32_t)mem_r32(fp + FT_SHIELD_DAMAGE);
        s_pp.shield_total = (int32_t)mem_r32(fp + FT_SHIELD_DAMAGE_TOTAL);
        float kb = mem_rf32(fp + FT_DAMAGE_KNOCKBACK);
        if (kb != 0.0f && (e = new_event(EV_DAMAGE))) {   // ProcParams' damage branch runs on this
            s_pp_event = (int)(e - s_hev);
            e->victim = fp_port(fp);
            int32_t dp = (int32_t)mem_r32(fp + FT_DAMAGE_PLAYER);
            e->attacker = (dp >= 0 && dp < MAX_PORTS && dp != e->victim) ? dp : -1;
            e->kb_raw = kb;
            float rp = mem_rf32(fp + FT_KNOCKBACK_RESIST_PASSIVE), rs = mem_rf32(fp + FT_KNOCKBACK_RESIST_STATUS);
            e->kb_resist = rs < rp ? rp : rs;
            e->angle = (int32_t)mem_r32(fp + FT_DAMAGE_ANGLE);
            e->element = (int32_t)mem_r32(fp + FT_DAMAGE_ELEMENT);
            e->lr_in = (int32_t)mem_r32(fp + FT_DAMAGE_LR);
            e->damage_kind = (int32_t)mem_r32(fp + FT_DAMAGE_KIND);
            e->percent_before = (int32_t)mem_r32(fp + FT_PERCENT_DAMAGE);
            e->status_before = (int32_t)mem_r32(fp + FT_STATUS_ID);
        }
        return 1;
    }
    case SYM_ftMainProcParams_RET0: {         // outcome: percent, hitlag, status
        uint32_t fp = s_pp_fp;
        if (!fp) return 1;
        int32_t hitlag = (int32_t)mem_r32(fp + FT_HITLAG_TICS);
        int32_t status = (int32_t)mem_r32(fp + FT_STATUS_ID);
        int port = fp_port(fp);
        if (s_pp_event >= 0) {
            e = &s_hev[s_pp_event];
            e->percent_after = (int32_t)mem_r32(fp + FT_PERCENT_DAMAGE);
            e->status_after = status;
            e->hitlag = hitlag;
        } else if (s_pp.shield_damage != 0) {  // the shield branch (ProcParams' else-if order)
            if ((e = new_event(EV_SHIELD_RESOLVE))) {
                e->victim = port;
                e->damage = s_pp.shield_damage;
                e->shield_total = s_pp.shield_total;
                e->shield_before = s_pp.shield_before;
                e->shield_after = (int32_t)mem_r32(fp + FT_SHIELD_HEALTH);
                e->hitlag = hitlag;
                e->status_after = status;
            }
        } else if (s_pp.push != 0) {           // the attacker's clank / shield push branch
            if ((e = new_event(EV_REBOUND))) {
                e->attacker = port;
                e->push = s_pp.push;
                e->rebound = s_pp.rebound;
                e->hitlag = hitlag;
                e->status_after = status;
            }
            if (port < MAX_PORTS) s_attacker_hitlag[port] = hitlag;
        } else if (s_pp.attack_damage != 0) {  // the attacker's own hitlag after hitting
            if (port < MAX_PORTS) s_attacker_hitlag[port] = hitlag;
        }
        s_pp_fp = 0;
        return 1;
    }
    case SYM_ftCommonDamageInitDamageVars: {  // (gobj, status_id_replace, damage, f32 knockback, angle, lr, index,
                                              //  element, damage_player_num, ...)
        uint32_t fp = mem_r32(a0 + GOBJ_USER_DATA);
        s_idv_fp = fp;
        s_idv_event = -1;
        if (fp == s_pp_fp && s_pp_event >= 0) {
            e = &s_hev[s_pp_event];
        } else if ((e = new_event(EV_DAMAGE))) {   // not from a hit: throws, releases, hazards
            e->victim = fp_port(fp);
            e->damage_kind = DAMAGE_KIND_STANDALONE;
            e->percent_before = (int32_t)mem_r32(fp + FT_PERCENT_DAMAGE);
        }
        if (!e) return 1;
        s_idv_event = (int)(e - s_hev);
        e->has_launch = 1;
        e->launch.status_replace = (int32_t)a1;
        e->launch.damage = (int32_t)a2;
        memcpy(&e->launch.knockback, &a3, 4);    // o32: a float after an int argument travels in a GPR
        e->launch.angle = (int32_t)mem_r32(sp + 0x10);
        e->launch.lr = (int32_t)mem_r32(sp + 0x14);
        e->launch.index = (int32_t)mem_r32(sp + 0x18);
        e->launch.element = (int32_t)mem_r32(sp + 0x1C);
        e->launch.player_num = (int32_t)mem_r32(sp + 0x20);
        e->launch.caller = cpu_gpr(31) - 8;
        if (e->damage_kind == DAMAGE_KIND_STANDALONE && e->launch.player_num != 0)
            e->attacker = port_of_player_num(e->launch.player_num);
        return 1;
    }
    case SYM_ftCommonDamageInitDamageVars_RET0:
        if (s_idv_fp && s_idv_event >= 0) {
            uint32_t fp = s_idv_fp;
            e = &s_hev[s_idv_event];
            e->launch.hitstun = (int32_t)mem_r32(fp + FT_HITSTUN_TICS);
            e->launch.vel_air[0] = mem_rf32(fp + FT_VEL_DAMAGE_AIR);
            e->launch.vel_air[1] = mem_rf32(fp + FT_VEL_DAMAGE_AIR + 4);
            e->launch.vel_ground = mem_rf32(fp + FT_VEL_DAMAGE_GROUND);
            if (e->damage_kind == DAMAGE_KIND_STANDALONE) {   // ProcParams won't fill these
                e->percent_after = (int32_t)mem_r32(fp + FT_PERCENT_DAMAGE);
                e->status_after = (int32_t)mem_r32(fp + FT_STATUS_ID);
            }
        }
        s_idv_fp = 0;
        return 1;
    }
    return 0;
}

static int on_break(probe_ctx *ctx, uint32_t pc)
{
    if (on_hit_hook(pc)) return 0;
    if (pc == SYM_n_alCSPSetVol) {   // $a1 is the volume (s16)
        cpu_set_gpr(5, 0);
        return 0;
    }
    if (pc == SYM_n_alCSPPlay) {   // $a0 is the player
        bgm_player_mute(cpu_gpr(4));
        return 0;
    }
    if (pc == SYM_gcRunAll && s_no_music)
        bgm_player_mute(mem_r32(SYM_gSYAudioCSPlayers));
    if (pc == SYM_gcRunAll && s_bgm_req && ++s_bgm_pass == 600) {
        uint32_t st = mem_r32(SYM_sSYAudioCSPlayerStatuses), ids = mem_r32(SYM_sSYAudioBGMPlayingIDs);
        if (st && ids) {
            mem_w32(ids, (uint32_t)(s_bgm_req - 1));
            mem_w8(st, 1);   // (the audio thread stops the stage's song, reads this one's sequence and plays it)
            fprintf(stderr, "ssb64 probe: BGM %d requested\n", s_bgm_req - 1);
        }
    }
    if (pc == SYM_FGM_PLAY || pc == SYM_FGM_PLAY_POS || pc == SYM_FGM_STOP) {
        if (s_tick >= 0 && s_nsfx < MAX_SFX_PER_TICK) {
            s_sfx[s_nsfx].id = cpu_gpr(4) & 0xFFFF;   // $a0 (the stop's is the player)
            s_sfx[s_nsfx].site = cpu_gpr(31) - 8;
            s_sfx[s_nsfx].kind = pc == SYM_FGM_STOP ? 2 : pc == SYM_FGM_PLAY_POS;
            s_nsfx++;
        }
        return 0;
    }
    if (pc == SYM_syUtilsRandIntRange) {
        s_intrange_site = cpu_gpr(31) - 8;
        s_intrange_range = (int32_t)cpu_gpr(4); // $a0
        return 0;
    }
    if (pc == SYM_syUtilsRandUShort || pc == SYM_syUtilsRandFloat) {
        if (s_tick >= 0) record_rng(pc);
        return 0;
    }
    static unsigned long hits;
    static int last_scene = -1;
    int scene = mem_r8(SYM_gSCManagerSceneData + SCDATA_SCENE_CURR);
    hits++;
    if (getenv("SSB64_PROBE_DEBUG") && (scene != last_scene || pc == SCENE_SWITCH_PC || hits % 600 == 0))
        fprintf(stderr, "[ssb64] hit %lu pc=%08x scene=%d links[3]=%08x bs=%08x\n", hits, pc, scene,
                mem_r32(SYM_gGCCommonLinks + 4 * FIGHTER_LINK), mem_r32(SYM_gSCManagerBattleState));
    last_scene = scene;
    if (pc == SCENE_SWITCH_PC) {
        if (s_play && s_setup_done) return 0;   // play: later scene changes are the game's own
        if (!s_setup_done) {
            if (mem_r32(SCENE_SWITCH_PC) != SCENE_SWITCH_OP) {
                fprintf(stderr, "ssb64 probe: unexpected opcode at %08x; not the US ROM?\n", SCENE_SWITCH_PC);
                return 1;
            }
            setup_battle();
            s_setup_done = 1;
            return 0;
        }
        // Back at the switch after the battle scene ended: the match is over.
        return 1;
    }

    if (pc == SYM_scVSBattleStartBattle) {
        // The default fighter desc lives in an overlay that the battle scene reloads from ROM,
        // so it can only be patched here: after the overlay load, before fighters are made.
        if (mem_r8(mem_r32(SYM_gSCManagerBattleState) + BS_GKIND) == K_GR_LAST && patch_last_wallpaper())
            return 1;
        if (s_skip_entry) {
            uint32_t a = SYM_dFTManagerDefaultFighterDesc + FTDESC_IS_SKIP_ENTRY_BYTE;
            mem_w8(a, mem_r8(a) | FTDESC_IS_SKIP_ENTRY_MASK);
            stub_function(SYM_ftCommonAppearSetStatus);
        }
        return 0;
    }

    // gcRunAll: only count ticks inside the battle scene once fighters exist.
    if (!s_setup_done || mem_r8(SYM_gSCManagerSceneData + SCDATA_SCENE_CURR) != K_SCENE_VSBATTLE)
        return 0;
    uint32_t bs = mem_r32(SYM_gSCManagerBattleState);
    if (bs != SYM_gSCManagerTransferBattleState || mem_r32(SYM_gGCCommonLinks + 4 * FIGHTER_LINK) == 0)
        return 0;

    if (s_play) {   // the match as the game built it, once (tools/test_emu_ssb64_boot.py waits for this line)
        static int reported;
        if (!reported) {
            reported = 1;
            int rules = mem_r8(bs + BS_GAME_RULES), limit = mem_r8(bs + BS_TIME_LIMIT);
            fprintf(stderr, "ssb64 probe: match started: stage %d, rules %s%s%s", mem_r8(bs + BS_GKIND),
                    rules & K_GAMERULE_STOCK ? "stock" : "", rules == (K_GAMERULE_STOCK | K_GAMERULE_TIME) ? "+" : "",
                    rules & K_GAMERULE_TIME ? "time" : "");
            if (limit == K_TIMELIMIT_INFINITE) fputs(", no time limit", stderr);
            else fprintf(stderr, ", %d min", limit);
            for (int p = 0; p < MAX_PORTS; p++) {
                uint32_t pl = bs + BS_PLAYERS + (uint32_t)p * SCPLAYER_SIZE;
                if (mem_r8(pl + SCPLAYER_PKIND) != K_PKIND_NOT)   // (stock_count: the stocks after this one)
                    fprintf(stderr, ", P%d %d stocks", p + 1, (int8_t)mem_r8(pl + SCPLAYER_STOCK_COUNT) + 1);
            }
            fputc('\n', stderr);
            fflush(stderr);
        }
        if (s_lock_on || m64probe_router()) {   // the match's ticks, counted as trace mode counts them: from the first gcRunAll with fighters
            s_tick++;
            ctx->tick = s_tick;
            m64probe_speed_gate(s_tick);   // the router's speed, pause and step (m64probe.c): before the tick takes its pads
            if (s_lock_on) lock_inject(s_tick);
        }
        return 0;
    }
    if (s_tick >= 0) {
        dump_state(ctx, s_tick);
        if (ctx->max_ticks && s_tick + 1 >= ctx->max_ticks) return 1;
    }
    s_tick++;
    ctx->tick = s_tick;
    apply_inputs(s_tick);
    return 0;
}

// The graphics task's frame buffer: the scheduler sets gSYSchedulerNextFramebuffer when the task starts
// and clears it at the swap request after it completes (ref: src/sys/scheduler.c
// sySchedulerCheckReadyFramebuffer, sySchedulerSetNextFramebuffer); the current one otherwise.
static uint32_t gfx_framebuffer(void)
{
    uint32_t fb = mem_r32(SYM_gSYSchedulerNextFramebuffer);
    return fb ? fb : mem_r32(SYM_gSYSchedulerCurrentFramebuffer);
}

const probe_module ssb64_probe = {
    .name = "ssb64",
    .breakpoints = s_breakpoints,
    .play_breakpoints = s_play_breakpoints,
    .init = init,
    .on_break = on_break,
    .gfx_framebuffer = gfx_framebuffer,
};
