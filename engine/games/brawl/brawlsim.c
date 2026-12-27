// brawlsim — run Brawl fighters on the core from a probe input script and write a trace in the
// probe's format (probes/TRACE.md), for comparison with tools/tracediff.py.
//
//   brawlsim --iso ISO --inputs SCRIPT --trace EXPECTED.jsonl [--feed collide|hits]... [--out OUT] [--ticks N]
//            [--dump-ic] [harness options, sm_harness.h]
//
// The script's percent directives are applied as the probe applies them. The expected trace (from
// probes/dolphin) supplies what the engine doesn't simulate yet:
//   - the fighters' entrances: each port appears on its first traced tick, in Entry, at the
//     traced position and facing (port 0 is created during the tick before the first record, so
//     it starts one animation frame in);
//   - the match flow: control is on from GO, the first tick a traced fighter's buttons are
//     nonzero (the tap-jump bit is held from then on);
//   - gameplay RNG draws (oracle points rng.*, ARCHITECTURE §4.6), matched by call site;
//   - with --feed collide, each tick's collision result (ARCHITECTURE §5.1 oracle feeding);
//   - with --feed hits, each tick's hit contacts (hit, shield and clank events), so resolution is
//     tested apart from detection and the pose it needs.
// The feed's bookkeeping (how many of a tick's logged draws it has served) is the harness's,
// outside the World; a rollback rewinds it.
//
// --sfx-out FILE.jsonl writes the sound events the sim emitted (brawl_sound.h, and the raw PSA sound
// events of the threads it runs), one JSON line each, with the sound each resolves to (brawl_audio.c).
// --wav-out FILE.wav renders them through Brawl's sound (brawl_audio.c) and the shared mixer, each event
// final at once (a plain run has no rollback), and prints the mix's loudness and safety counters.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_label.h"
#include "au_wav.h"
#include "brawl_article.h"
#include "brawl_audio.h"
#include "brawl_cam.h"
#include "brawl_env.h"
#include "brawl_fighters.h"
#include "brawl_hitfx.h"
#include "brawl_vfx.h"
#include "brawl_fxevent.h"
#include "brawl_game.h"
#include "sm_player.h"
#include "brawl_hit.h"
#include "brawl_uniq.h"
#include "brawl_script.h"
#include "brawl_status.h"
#include "sm_harness.h"
#include "brawl_gimmick.h"
#include "sm_json.h"
#include "sm_cache.h"

#define MAX_TICKS 20000
#define MAX_EVENTS 4096

typedef struct { long tick; int port; u32 buttons; int sx, sy, cx, cy, la, ra; } InputEvent;

static Json *s_trace[MAX_TICKS];
static long s_ntrace;
static InputEvent s_ev[MAX_EVENTS];
static int s_nev;
static char s_name[4][32];
static char s_stage[32] = "FINAL";
static bool s_feed_collide, s_feed_hits;
static bool s_hits;
// "percent <port> <value> [<tick>]" (probes/TRACE.md §1): as the probe applies it, at the start of that
// tick, or of the tick after the port's fighter is created, whichever is later
#define MAX_PCT 16
typedef struct { int port; f32 value; long tick; } PctEvent;
static PctEvent s_pct[MAX_PCT];
static int s_npct;   // the expected trace has hit fields (probes/TRACE.md §2.1): so does ours
static InputRaw s_held[MAX_TICKS][4];
static long s_first[4] = { -1, -1, -1, -1 };   // each port's first traced tick
static s32 s_slot[4] = { -1, -1, -1, -1 };      // the entity slot kept for a fighter that appears later (spawn)
static long s_go = -1;
static CharId s_chr[4];
static s32 s_body_chr[4][2] = { { -1, -1 }, { -1, -1 }, { -1, -1 }, { -1, -1 } };
static s32 s_body_slot[4][2] = { { -1, -1 }, { -1, -1 }, { -1, -1 }, { -1, -1 } };
static bool s_solo[4];   // a Pokemon without its Trainer (the probe's NAME_solo): no other forms
static bool s_pokemon[4];   // a Pokemon with its Trainer (scan_flow: its Standby is not the fighter's entrance)   // a player's other form (Zelda <-> Sheik), loaded for the swap of Transform (brawl_players.c)

static void die(const char *msg) { fprintf(stderr, "brawlsim: %s\n", msg); exit(1); }

static u32 parse_buttons(const char *s)
{
    u32 b = 0;
    if (!strcmp(s, "-")) return 0;
    for (; *s; s++) switch (*s) {
        case 'A': b |= SM_BTN_A; break; case 'B': b |= SM_BTN_B; break; case 'X': b |= SM_BTN_X; break;
        case 'Y': b |= SM_BTN_Y; break; case 'Z': b |= SM_BTN_Z; break; case 'R': b |= SM_BTN_R; break;
        case 'L': b |= SM_BTN_L; break; case 'S': b |= SM_BTN_START; break;
        case 'u': b |= SM_BTN_DU; break; case 'd': b |= SM_BTN_DD; break; case 'l': b |= SM_BTN_DL; break; case 'r': b |= SM_BTN_DR; break;
    }
    return b;
}

static void load_script(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) die("cannot open input script");
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *h = strchr(line, '#');
        if (h) *h = 0;
        char *tok[12];
        int n = 0;
        for (char *t = strtok(line, " \t\r\n"); t && n < 12; t = strtok(NULL, " \t\r\n")) tok[n++] = t;
        if (!n) continue;
        if (!strcmp(tok[0], "fighters")) {
            for (int i = 1; i < n && i <= 4; i++) {
                snprintf(s_name[i - 1], sizeof s_name[0], "%s", strcmp(tok[i], "-") ? tok[i] : "");
                // the probe's own names of a Pokemon with and without its Trainer (pokezenigame_trainer / _solo)
                char *u = strrchr(s_name[i - 1], '_');
                if (u && (!strcmp(u, "_trainer") || !strcmp(u, "_solo"))) {
                    s_solo[i - 1] = !strcmp(u, "_solo");
                    *u = 0;
                }
                s_pokemon[i - 1] = !s_solo[i - 1] && (!strcmp(s_name[i - 1], "pokezenigame") || !strcmp(s_name[i - 1], "pokefushigisou") || !strcmp(s_name[i - 1], "pokelizardon"));
            }
        } else if (!strcmp(tok[0], "percent") && n >= 3 && s_npct < MAX_PCT) {
            s_pct[s_npct++] = (PctEvent){ atoi(tok[1]), (f32)atof(tok[2]), n >= 4 ? atol(tok[3]) : 0 };
        } else if (!strcmp(tok[0], "stage") && n > 1) {
            snprintf(s_stage, sizeof s_stage, "%s", tok[1]);
            for (char *c = s_stage; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
            // the probe's names for stages whose disc file has a suffix (brawl_probe.c kBrawlStageKinds)
            if (!strcmp(s_stage, "VILLAGE") || !strcmp(s_stage, "SMASHVILLE")) snprintf(s_stage, sizeof s_stage, "VILLAGE_00_en");
            else if (!strcmp(s_stage, "MADEIN") || !strcmp(s_stage, "WARIOWARE")) snprintf(s_stage, sizeof s_stage, "MADEIN_en");
            else if (!strcmp(s_stage, "PICTCHAT") || !strcmp(s_stage, "PICTOCHAT")) snprintf(s_stage, sizeof s_stage, "PICTCHAT_en");
            else if (!strcmp(s_stage, "DELFINO")) snprintf(s_stage, sizeof s_stage, "DOLPIC");
        } else if (n >= 5 && s_nev < MAX_EVENTS && tok[0][0] >= '0' && tok[0][0] <= '9') {
            InputEvent *e = &s_ev[s_nev++];
            *e = (InputEvent){ atol(tok[0]), atoi(tok[1]), parse_buttons(tok[2]), atoi(tok[3]), atoi(tok[4]), 0, 0, 0, 0 };
            if (n >= 7) { e->cx = atoi(tok[5]); e->cy = atoi(tok[6]); }
            if (n >= 9) { e->la = atoi(tok[7]); e->ra = atoi(tok[8]); }
        }
    }
    fclose(f);
}

static void load_trace(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) die("cannot open expected trace");
    static char line[1 << 22];
    while (fgets(line, sizeof line, f) && s_ntrace < MAX_TICKS) {
        Json *j = json_parse(line);
        if (!j) continue;
        long t = (long)json_num(json_get(j, "tick"), -1);
        if (t >= 0 && t < MAX_TICKS) { s_trace[t] = j; if (t + 1 > s_ntrace) s_ntrace = t + 1; }
    }
    fclose(f);
}

static const Json *traced_fighter(long tick, int port)
{
    if (tick < 0 || tick >= s_ntrace || !s_trace[tick]) return NULL;
    const Json *fs = json_get(s_trace[tick], "fighters");
    for (int i = 0; fs && i < fs->nkids; i++)
        if ((int)json_num(json_get(&fs->kids[i], "port"), -1) == port) return &fs->kids[i];
    return NULL;
}

static Vec3 jvec3(const Json *a)
{
    return v3((f32)json_num(json_at(a, 0), 0), (f32)json_num(json_at(a, 1), 0), (f32)json_num(json_at(a, 2), 0));
}

static void build_inputs(long ticks)
{
    InputRaw held[4];
    memset(held, 0, sizeof held);
    int next = 0;
    for (long t = 0; t < ticks; t++) {
        while (next < s_nev && s_ev[next].tick <= t) {
            InputEvent *ev = &s_ev[next++];
            if (ev->port >= 0 && ev->port < 4) {
                InputRaw *r = &held[ev->port];
                r->buttons = ev->buttons;
                r->stick_x = (s16)ev->sx;
                r->stick_y = (s16)ev->sy;
                r->cstick_x = (s16)ev->cx;
                r->cstick_y = (s16)ev->cy;
                r->l_analog = (u8)ev->la;
                r->r_analog = (u8)ev->ra;
            }
        }
        memcpy(s_held[t], held, sizeof held);
    }
}

// Match flow from the trace: when each port appears, and GO.
static void scan_flow(void)
{
    for (long t = 0; t < s_ntrace; t++) {
        for (int p = 0; p < 4; p++) {
            const Json *f = traced_fighter(t, p);
            if (!f) continue;
            // (a Pokemon with its Trainer waits in Standby, 18 ticks, until the ball opens: its fighter enters after that)
            if (s_first[p] < 0 && !(json_num(json_get(f, "state"), 0) == 0x10B && t < 40 && json_num(json_get(f, "port"), 0) >= 0 && s_pokemon[p])) s_first[p] = t;
            if (json_get(f, "hurtboxes")) s_hits = true;
            if (s_go < 0 && json_num(json_get(f, "buttons"), 0) != 0) s_go = t;
        }
    }
}

// --- oracle source -----------------------------------------------------------------------------

// (raw: the draw's mtRand word, which randf's callers turn into the float themselves: brawl_randf)
// A site in a fighter's REL module has no name in the map: its trace entry has only the call's address ("site"; the module
// loads at the same address every run), matched when `caller` starts with "@".
static const struct { const char *purpose, *caller; bool raw; } kRngSites[] = {
    { "rng.wait_motion", "getRandomMotionKind", false },
    { "rng.wait_rand", "systemCmdFuncWaitRnadi/[soAnimCmdInterpreter]", false },   // 01 04 Wait Random (the dying Pikmin's wait before it rises)
    { "rng.pikmin_variation", "@0x80a6b9ec", true },   // Olimar's next Pikmin colour (ftPikminTransactor::getPikminVariation: randf)
    { "rng.squat_wait_motion", "getRandomMotionKind", false },
    { "rng.damage_motion", "initNormalDamage/[ftStatusUniqProcessDamage]", false },
    { "rng.die", "checkEstablishSub/[soGeneralTermDisideModuleImpl]", false },   // requirement 0x2B (Roll A Die): randi(n)
    { "rng.damage_motion_fly", "initNormalDamage/[ftStatusUniqProcessDamageFly]", false },
    { "rng.jostle_side", "move/[soJostle]", false },
    { "rng.voice", "notifyEventAnimCmd/[Fighter]", true },   // a voice clip's pick (Fighter::notifyEventAnimCmd: randi(count)); the raw word
    { "rng.ko_voice", "initStatus/[ftStatusUniqProcessDead]", false },
    { "rng.dead_up", "@0x8087c2f8", false },    // the top KO's mode (ftStatusUniqProcessDead::initStatus: randi(100) + 1 against IC 23099)
    { "rng.dead_fall_voice", "execStatus/[ftStatusUniqProcessDead]", true },   // the screen KO's voice (randi of voice list 1's count)   // the KO voice's alternate: randi(6) == 0 (brawl_sound_ko)
    { "rng.nana_stray_pct", "child_update/[aiInput]/ai_input.o+0x3e0", false },    // Nana's stray count (aiInput::child_update): randi(100) against +0xd7
    { "rng.nana_stray_wait", "child_update/[aiInput]/ai_input.o+0x404", false },   // ... and randi(+0xd5 + 1), the count's random part
    { "rng.nana_down_wait", "md_down/[aiInput]/ai_input.o+0x6c", true },     // Nana down / on a ledge (aiInput::md_down): the wait's randf (on a ledge; down is another site, unrecorded)
    { "rng.nana_down_pick", "md_down/[aiInput]/ai_input.o+0x264", true },    // ... and the get-up option's
    { "rng.nana_act_select", "select_action/[aiParam]/ai_param.o+0x158", true },   // Nana's act mode (brawl_ai_act.c): select_action's ratio draw of a one-act situation
    { "rng.nana_act_select_n", "select_action/[aiParam]/ai_param.o+0x2b0", true }, // ... its pick among several acts
    { "rng.nana_act_change", "act_change/[aiAct]/ai_act.o+0x3b4", true },          // aiAct::act_change's draw (+0x110: the return goal's point on the floor)
    { "rng.nana_act_value", "get_script_value/[aiAct]/ai_act.o+0x88", true },      // a script's random value (kind 0x100e)
    { "rng.nana_cpu_md", "change_md/[aiInput]/ai_input.o+0x19c", true },          // Nana's whole CPU (brawl_ai_act.c brawl_ai_cpu): change_md's attack / defend draw
    { "rng.nana_cpu_target", "target_check/[aiInput]/ai_input.o+0x16c", true },   // ... target_check's draw per opponent
    { "rng.nana_list", "get_act_list_id/[aiParam]/ai_param.o+0x174", true },      // ... a command list's pick
    { "rng.nana_cmd_test", "calc_command_param/[aiParam]/ai_param.o+0xf0", true },   // ... a command's hold: which range
    { "rng.nana_cmd_low", "calc_command_param/[aiParam]/ai_param.o+0x100", true },   // ... the short hold
    { "rng.nana_cmd_high", "calc_command_param/[aiParam]/ai_param.o+0x120", true },  // ... the long hold
    { "rng.nana_cmd_keep", "calc_command_param/[aiParam]/ai_param.o+0x154", true },  // ... the second byte's keep
    { "rng.nana_cmd_test4", "calc_command_param/[aiParam]/ai_param.o+0x98", true },  // ... a smash's (commands 4..6) hold: which range
    { "rng.nana_cmd_low4", "calc_command_param/[aiParam]/ai_param.o+0xa8", true },   // ... its short hold
    { "rng.nana_cpu_react", "update/[aiInput]/ai_input.o+0x3dd8", true },         // ... the reaction count aiInput+0x3f
    { "rng.slip", "isSlip/[ftUtil]", true },
    { "rng.slip_damage", "isSlipDamage/[ftUtil]", true },
    { "rng.damage_fly_roll", "getDamageFlyStatus/[soDamageUtilActor]", true },   // Damage_Fly or Damage_Fly_Roll (soDamageUtilActor::getDamageFlyStatus: randf)
    { "rng.wall_damage", "initStatus/[ftStatusUniqProcessDamageFlyReflect]", true },   // a wall bounce's WallDamage or DamageFall (randf against 0.3)
    { "rng.zwater_team", "@0x80a7d310", true },   // Squirtle's Water Gun (ftPokeZenigameTransactor::activeArticle): a draw before the drop is made, unused
    { "rng.zwater_size", "@0x80a80734", true },   // the drop's scale (wnPokeZenigameWater::activate)
    { "rng.lbreath_angle", "@0x80a73cd8", true },   // Charizard's Flamethrower flame (ftPokeLizardonTransactor::activeArticle): the spread of its aim
    { "rng.lbreath_speed", "@0x80a77ad8", true },   // ... and its speed in the weapon's range (wnPokeLizardonBreath::activate)
    { "rng.rock_angle", "@0x8107e320", true },      // Charizard's Rock Smash stone (m116:10800): its angle around the rock's, randf
    { "rng.rock_vis", "@0x8107e420", false },       // ... which of its two models, randi(2)
    { "rng.leaf_spin", "@0x81090ef0", true },     // Ivysaur's Razor Leaf (wnPokeFushigisouLeafCutter::activate, m116:2324c): the spin
    { "rng.leaf_wobble", "@0x810916ec", true },   // ... and its heading wobble every third frame (the Move status, m116:23ba8)
    { "rng.fludd_pos", "@0x81092ae4", true },    // Mario's F.L.U.D.D. nozzle (m91:13358): the drop's offset along the nozzle
    { "rng.fludd_size", "@0x81095cf4", true },   // the drop's scale (m91:16554)
    { "rng.shell_x", "@0x80abafc4", true },      // Snake's mortar shell (wnSnakeTrenchMortarBullet::activate): the drift, randaf
    { "rng.blizzard_angle", "@0x8108f194", true }, // the Ice Climbers' Blizzard ice (wnPopoBlizzard::activate, m105:17e50): its angle in the range
    { "rng.shell_rot", "@0x80abb104", true },    // its spin, randf
    { "rng.breath_angle", "@0x80a392cc", true }, // Bowser's Fire Breath flame (ftKoopaTransactor::activeArticle): the spread of its aim
    { "rng.wbike_turn", "@0x8109021c", false },   // Wario's bike, TurnStart (wnWarioBikeStatusUniqProcessTurnStart::initStatus): randi(14), whether it falls over
    { "rng.breath_speed", "@0x80a3aef4", true }, // its speed in the range (wnKoopaBreath::activate)
    { "rng.dbarrel_aim", "@0x810965b0", true },   // Diddy's torn-off Rocketbarrel (wnDiddyBarrelStatusUniqProcess::execStatus): the heading it turns toward, randf
    { "rng.dedede_type", "@0x81082a60", true },  // King Dedede's Waddle Dee Toss: which minion (SpecialWaddledeeThrow::initStatus's randf)
    { "rng.follower_start", "@0x81094788", false },   // the minion's first walk length (wnDededeFollowerStatusUniqProcess::initStatus, randi)
    { "rng.follower_pick", "@0x81095280", false },    // its next action (m117:22b20)
    { "rng.follower_walk", "@0x8109530c", false },    // ... and how long it walks first
    { "rng.follower_pick2", "@0x81095400", false },   // the Doo's version (m117:22cf0)
    { "rng.follower_walk2", "@0x81095464", false },
    { "rng.spore_speed", "@0x80a435ac", true },   // Peach's Toad spores (wnPeachKinopioSporeKineticTransactor::changeKinetic): the speed's draw,
    { "rng.spore_side", "@0x80a435dc", true },    // the side of the heading (below the horizontal or above),
    { "rng.spore_angle", "@0x80a435f8", true },   // and how far off it
    { "rng.peach_lot", "lotSimple/[soUtilityLotService]", false },   // Peach's Vegetable: randi(80), 0 for an uncommon item
    { "rng.peach_lot_table", "lotTable/[soUtilityLotService]", true },   // ... and which one (randf over the table's weights: Bob-omb 2, Mr. Saturn 3, Beam Sword 1)
    { "rng.peach_face", "@0x809916fc", true },   // the turnip face (Item::notifyEventAnimCmd: randf)
    { "rng.needle_pos_g", "@0x80a47294", false },   // Sheik's needle (ftSheikTransactor::activeArticle): its height, randi(9), on the ground
    { "rng.needle_pos_a", "@0x80a472d4", false },   // ... and in the air
    { "rng.needle_touch", "@0x80a4c03c", false },   // Move::execFixPos: randi(5), 0 stays where it met the stage, else it jumps
    { "rng.needle_hit", "@0x80a4b534", false },     // wnSheikNeedle::notifyEventCollisionAttackCheck: randi(3), 0 jumps off the fighter, else it goes
    { "rng.needle_drop_sign", "@0x80a4c348", false }, { "rng.needle_drop_spin", "@0x80a4c364", false }, { "rng.needle_drop_e1", "@0x80a4c380", false },
    { "rng.needle_drop_brake", "@0x80a4c394", false }, { "rng.needle_drop_up", "@0x80a4c3e0", false },   // Drop::initStatus: sign and spin (presentation), the table draws
    { "rng.needle_jump_sign1", "@0x80a4c974", false }, { "rng.needle_jump_spin", "@0x80a4c990", false }, { "rng.needle_jump_sign2", "@0x80a4c9a8", false },
    { "rng.needle_jump_side", "@0x80a4c9c4", false }, { "rng.needle_jump_e2", "@0x80a4c9dc", false }, { "rng.needle_jump_brake", "@0x80a4c9f0", false },
    { "rng.needle_jump_up", "@0x80a4ca3c", false },   // Jump::initStatus
    { "rng.lucario_flicker", "@0x80aab840", true },   // Lucario's Aura Sphere wobble (flicker_move: randf every IC 24001 frames)
    { "rng.gnw_food", "@0x80a59120", false },     // Mr. Game & Watch's Chef (ftGameWatchTransactor::activeArticle): which food, among those not used last
    { "rng.gnw_launch", "@0x80a59250", false },   // ... and its launch row, randi(4)
    { "rng.gnw_judge", "@0x81085690", false },    // Judge (ftGamewatchStatusUniqProcessSpecialS::initStatus): the number among those not shown last, weighted
    { "rng.sonic_homing", "@0x80ac7784", true },  // Sonic's Homing Attack (ftSonicKineticTransactor::changeKineticSub, type 104): the flight's spread, randf
    { "rng.peach_fsmash", "@0x81097a18", false }, // Peach's forward smash (ftPeachStatusUniqProcessAttackS4Start::initStatus): randi(3) until it differs from the last one
    { "rng.dolpic_route", "@0x81157cec", true },
    { "rng.plankton_chance", "@0x8114fd48", true },   // Hanenbow's scheduler (stPlankton vf240, m74:17dc in st_plankton.rel): whether a pattern
    { "rng.plankton_pick", "@0x8114fd64", true },     // ... which pattern
    { "rng.plankton_repeat", "@0x8114fdc0", true },   // ... and its repeats (brawl_gimmick.c pl_sched)
    { "rng.kirby_stone", "@0x8106c710", false },   // Kirby's Stone (StoneStart::initStatus -> m96:b3f8): randi(3) + 1 bodies on from the last one  // Delfino Plaza's next leg (stDolpic vf244, m46:1ee8 in st_dolpic.rel): randf at each junction (brawl_ground.c)
};
static long s_rng_tick = -1;
static int s_rng_used[SM_ARRAY_COUNT(kRngSites)];   // this tick's draws taken, per caller

static bool oracle_rng(const char *point, u32 tick, u32 *out)
{
    const char *caller = NULL;
    int site = -1;
    for (int i = 0; i < SM_ARRAY_COUNT(kRngSites); i++)
        if (!strcmp(point, kRngSites[i].purpose)) caller = kRngSites[i].caller, site = i;
    if (!caller || tick >= (u32)s_ntrace || !s_trace[tick]) return false;
    if ((long)tick != s_rng_tick) { s_rng_tick = tick; memset(s_rng_used, 0, sizeof s_rng_used); }
    const Json *rng = json_get(s_trace[tick], "rng");
    int seen = 0;
    for (int i = 0; rng && i < rng->nkids; i++) {
        const Json *c = json_get(&rng->kids[i], caller[0] == '@' ? "site" : "caller");
        if (!c || c->type != JSON_STR || strncmp(c->str, caller + (caller[0] == '@'), strlen(caller + (caller[0] == '@')))) continue;
        if (seen++ < s_rng_used[site]) continue;
        s_rng_used[site]++;
        *out = kRngSites[site].raw ? (u32)json_num(json_get(&rng->kids[i], "raw"), 0)
                                   : (u32)(s32)json_num(json_get(&rng->kids[i], "value"), 0);
        return true;
    }
    return false;
}

static s32 port_entity_index(const World *w, int port)
{
    for (s32 k = 0; k < w->nentities; k++)
        if (w->entities[k].kind == SM_KIND_FIGHTER && w->entities[k].fighter.port == port) return k;
    return -1;
}

// "hit.contacts": the tick's traced hit, shield and clank events on one victim.
static bool oracle_contacts(World *w, s32 entity, u32 tick, BrawlContactFeed *o)
{
    if (tick >= (u32)s_ntrace || !s_trace[tick]) return false;
    memset(o, 0, sizeof *o);
    int vport = w->entities[entity].fighter.port;
    const Json *evs = json_get(s_trace[tick], "events");
    for (int i = 0; evs && i < evs->nkids && o->n < BRAWL_FEED_CONTACTS; i++) {
        const Json *e = &evs->kids[i];
        const Json *ty = json_get(e, "type");
        if (!ty || ty->type != JSON_STR) continue;
        u8 kind;
        if (!strcmp(ty->str, "hit")) kind = SM_HEV_HIT;
        else if (!strcmp(ty->str, "shield")) kind = SM_HEV_SHIELD;
        else if (!strcmp(ty->str, "clank")) kind = SM_HEV_CLANK;
        else if (!strcmp(ty->str, "grab")) kind = SM_HEV_GRAB;
        else continue;
        if (kind == SM_HEV_HIT && !json_get(e, "hitbox")) continue;   // a throw's release: not a contact
        // A clank side is logged in its hitbox owner's ("attacker") pass, so it's fed to that
        // fighter, naming the other fighter ("victim") in `attacker`.
        bool clank = kind == SM_HEV_CLANK;
        if ((int)json_num(json_get(e, clank ? "attacker" : "victim"), -1) != vport) continue;
        s32 ai = port_entity_index(w, (int)json_num(json_get(e, clank ? "victim" : "attacker"), -1));
        if (ai < 0) continue;
        o->c[o->n].kind = kind;
        o->c[o->n].attacker = (s8)ai;
        o->c[o->n].hitbox = (s8)json_num(json_get(e, "hitbox"), 0);
        o->c[o->n].other = (s8)json_num(json_get(e, kind == SM_HEV_CLANK ? "victim_hitbox" : "hurtbox"), -1);
        o->n++;
    }
    return true;
}

static bool oracle_get(OracleSource *src, s32 entity, const char *point, u32 tick, void *out, size_t size)
{
    World *w = src->user;
    if (!strncmp(point, "rng.", 4) && size == sizeof(u32)) return oracle_rng(point, tick, out);
    if (entity >= 0 && s_feed_hits && !strcmp(point, "hit.contacts") && size == sizeof(BrawlContactFeed))
        return oracle_contacts(w, entity, tick, out);
    if (entity < 0 || strcmp(point, "collide") || !s_feed_collide || size != sizeof(BrawlCollOracle)) return false;
    // The trace holds the end of the tick, after the hit phases: a tick on which this fighter was
    // hit, shielded, clanked or grabbed isn't fed (the launch or the catch would come before its cause).
    int port = w->entities[entity].fighter.port;
    const Json *evs = json_get(s_trace[tick], "events");
    for (int i = 0; evs && i < evs->nkids; i++) {
        const Json *ty = json_get(&evs->kids[i], "type");
        if (!ty || ty->type != JSON_STR || !strcmp(ty->str, "hit") || !strcmp(ty->str, "di")) continue;
        if ((int)json_num(json_get(&evs->kids[i], "victim"), -1) == port ||
            (strcmp(ty->str, "damage") && (int)json_num(json_get(&evs->kids[i], "attacker"), -1) == port))
            return false;
    }
    const Json *now = traced_fighter((long)tick, w->entities[entity].fighter.port);
    if (!now) return false;
    BrawlCollOracle *o = out;
    o->pos = jvec3(json_get(now, "pos"));
    o->situation = (s32)json_num(json_get(json_get(json_get(now, "x"), "brawl"), "situation"), 0);
    // on a ledge the statuses place the fighter (and the catch tick's record is already the catch's
    // placement, after the map correction), and out of play the KO has moved it (Dead's clamp to the
    // blast line, the revival point): not fed
    if (o->situation == 1 || o->situation == 5) return false;
    return true;
}

// --- --sfx-out / --wav-out -----------------------------------------------------------------------------

#define MAX_SFX 32768
#define SFX_ENTS 16
typedef struct SfxRec { long tick; s32 port; SimEvent ev; AuCauseRaw why; } SfxRec;
static SfxRec s_sfx[MAX_SFX];
static int s_nsfx;
static Sim *s_sfx_sim;
static f32 s_ent_x[MAX_TICKS][SFX_ENTS];   // each tick's entity x (the render's positional pan)
static u8 s_ent_known[MAX_TICKS][SFX_ENTS];

static s32 entity_port(const World *w, s32 i)
{
    if (i < 0 || i >= w->nentities) return -1;
    const Entity *e = &w->entities[i];
    if (e->kind == SM_KIND_FIGHTER) return e->fighter.port;
    if (e->kind == SM_KIND_ARTICLE) {   // an article speaks for its owner
        s32 o = (s32)(e->link.owner & 0xFF);
        if (o >= 0 && o < w->nentities && w->entities[o].kind == SM_KIND_FIGHTER) return w->entities[o].fighter.port;
    }
    return -1;
}

// --- --fx-out: our effect requests, the counterpart of the Dolphin probe's BRAWL_PROBE_FX log ---------------------
// One JSONL line per request, in the probe's key names (tools/fxdiff.py lines the two up): the graphic-effect script
// events the sim leaves for presentation (brawl_fxevent.h, kinds 0x1100..0x1115) and the house hit spark that
// presentation derives from the hit log (engine/fx/vfx_house.c vfx_house_derive: one spark per SM_HEV_HIT, coloured by
// the hitbox's element). Nothing else spawns an effect in our engine: no victim-body effect, no shake, no quake.
// The harness re-simulates ticks (snapshot checks, resims), so an event is kept once per (tick, entity, seq), the last
// emission winning (as --sfx-out does), and the file is written at the end.
#define MAX_FXR 16384
typedef struct FxRec { long tick; s32 entity; u32 seq; char line[420]; } FxRec;
static FxRec *s_fxr;
static int s_nfxr;
static const char *s_fx_path;
static Sim *s_fx_sim;
static void sfx_emit(void *user, const SimEvent *ev);

static f32 fx_f(u32 u)
{
    f32 f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static bool fx_rec_has(long tick, s32 entity, u32 seq)
{
    for (int i = s_nfxr - 1; i >= 0 && s_fxr[i].tick >= tick; i--)
        if (s_fxr[i].tick == tick && s_fxr[i].entity == entity && s_fxr[i].seq == seq) return true;
    return false;
}

static FxRec *fx_rec(long tick, s32 entity, u32 seq)
{
    for (int i = s_nfxr - 1; i >= 0 && s_fxr[i].tick >= tick; i--)
        if (s_fxr[i].tick == tick && s_fxr[i].entity == entity && s_fxr[i].seq == seq) return &s_fxr[i];
    if (s_nfxr == MAX_FXR) return NULL;
    FxRec *r = &s_fxr[s_nfxr++];
    r->tick = tick, r->entity = entity, r->seq = seq;
    return r;
}

// --- --fx-life-out: how long OUR effects live (the counterpart of the probe's ecNew / ecEnd rows) ----------------------
// The presentation's Brawl adapter (brawl_vfx.c) is run headless over the sim's cosmetic events, on a stand-in GPU (model uploads
// are dummies; nothing is drawn): per tick the events of that tick spawn, then the adapter steps once, as the app's vfx_frame does.
// One row per instance start ("vNew") and end ("vEnd", the tick whose step removed it; "why") or "vAlive" at the end of the run.
static BrawlVfx *s_life;
static VfxGame s_life_g;
static FILE *s_life_f;
static long s_life_done = -1, s_life_tick;
static SimEvent s_life_pend[512];
static int s_life_np;

static void life_row(void *user, const BrawlVfxTraceRow *r)
{
    (void)user;
    const World *w = &s_fx_sim->world;
    if (r->pts) {   // a weapon trail's step: its samples newest first, two edge points each (tools/trailcmp.py against the probe's ecTrace rows)
        fprintf(s_life_f, "{\"tick\":%ld,\"fn\":\"v%c%s\",\"tid\":%u,\"type\":%u,\"owner\":%d,\"age\":%u,\"fade\":%.6g,\"filled\":%u,\"pts\":[", s_life_tick, r->what[0] - 32,
                r->what + 1, r->tid, r->gid, entity_port(w, r->ent), r->age, r->fade, r->npts);
        for (u32 i = 0; i < r->npts * 6; i++) fprintf(s_life_f, "%s%.6g", i ? "," : "", r->pts[i]);
        fputs("]}\n", s_life_f);
        return;
    }
    fprintf(s_life_f,
            "{\"tick\":%ld,\"fn\":\"v%c%s\",\"id\":%u,\"file\":%u,\"idx\":%u,\"owner\":%d,\"age\":%u,\"why\":\"%s\",\"ptcl\":%d,\"model\":%d,\"follow\":%d,\"world\":%d,"
            "\"bone\":%d,\"pos\":[%.6g,%.6g,%.6g],\"rot\":[%.6g,%.6g,%.6g],\"scale\":%.6g,\"mframe\":%u,\"mlife\":%u}\n",
            s_life_tick, r->what[0] - 32, r->what + 1, r->gid, r->gid >> 16, r->gid & 0xFFFF, entity_port(w, r->ent), r->age, r->why, r->ptcl_alive, r->model, r->follow,
            r->world, r->bone, r->pos[0], r->pos[1], r->pos[2], r->rot[0], r->rot[1], r->rot[2], r->scale, r->mframe, r->mlife);
}

static void *life_model_create(void *user, const RmModel *rm) { (void)user, (void)rm; return (void *)1; }
static void life_model_destroy(void *user, void *m) { (void)user, (void)m; }

static void life_tick(long t, const World *w)
{
    if (!s_life || t <= s_life_done) return;
    s_life_done = t, s_life_tick = t;
    int k = 0;
    SimEvent now[64];
    int nn = 0;
    for (int i = 0; i < s_life_np; i++) {
        if ((long)s_life_pend[i].tick <= t && nn < 64) now[nn++] = s_life_pend[i];
        else s_life_pend[k++] = s_life_pend[i];
    }
    s_life_np = k;
    for (int i = 0; i < nn; i++) {
        FxInst fi;
        memset(&fi, 0, sizeof fi);
        fi.alive = 1, fi.tick = (u64)t, fi.ev = now[i];
        s_life_g.spawn(s_life_g.self, &fi, w, 0);
    }
    s_life_g.step(s_life_g.self, w);
}

static void fx_hitfx(const World *w, const SimEvent *ev);
static void fx_emit(void *user, const SimEvent *ev)
{
    if (s_life && s_life_g.want(s_life_g.self, ev) && (long)ev->tick > s_life_done) {
        int at = -1;
        for (int i = 0; i < s_life_np; i++)
            if (s_life_pend[i].tick == ev->tick && s_life_pend[i].entity == ev->entity && s_life_pend[i].seq == ev->seq && s_life_pend[i].kind == ev->kind) at = i;
        if (at < 0 && s_life_np < 512) at = s_life_np++;
        if (at >= 0) s_life_pend[at] = *ev;
    }
    if (s_fxr && ev->kind == BRAWL_EV_HIT_FX && ev->nargs >= BHF_NARGS) fx_hitfx(&s_fx_sim->world, ev);
    if (s_fxr && ev->kind == 0x2111) {   // a code-requested camera quake: the game's cmReqQuake row
        FxRec *r = fx_rec((long)ev->tick, ev->entity, 2300);
        if (r) snprintf(r->line, sizeof r->line, "{\"tick\":%u,\"game_frame\":%u,\"fn\":\"cmReqQuake\",\"owner\":-1,\"r\":[%u],\"script\":false}\n", ev->tick, ev->tick + 3, ev->nargs >= 3 && ev->args[2] ? ev->args[2] : 4u);
    }
    if (s_fxr && ev->kind == 0x2110 && ev->nargs >= 2) {   // a common-effect script's colour flash: the game's reqCommon(index) row
        u32 key = 2250u + ev->args[1];   // (2200 is the hit's shake row: a flash on the hit's tick replaced it)
        while (fx_rec_has((long)ev->tick, ev->entity, key)) key += 256;   // (two requests of one script on a tick are two rows: Zelda's vanish)
        FxRec *r = fx_rec((long)ev->tick, ev->entity, key);
        if (r)
            snprintf(r->line, sizeof r->line, "{\"tick\":%u,\"game_frame\":%u,\"fn\":\"reqCommon\",\"owner\":%d,\"r\":[%u,0],\"script\":true}\n", ev->tick, ev->tick + 3,
                     entity_port(&s_fx_sim->world, ev->entity), ev->args[1]);
    }
    if (s_fxr && ev->kind >= 0x1100 && ev->kind <= 0x111F && ev->nargs >= 5) {
        const World *w = &s_fx_sim->world;
        const u32 *a = ev->args;
        const Entity *e = ev->entity >= 0 && ev->entity < w->nentities ? &w->entities[ev->entity] : NULL;
        FxRec *r = fx_rec((long)(s32)ev->tick, ev->entity, ev->seq);
        if (r) {
            size_t n = (size_t)snprintf(r->line, sizeof r->line, "{\"tick\":%u,\"game_frame\":%u,\"seq\":%u,\"fn\":\"gfx%04X\",\"owner\":%d", ev->tick, ev->tick + 3, ev->seq,
                                        ev->kind, entity_port(w, ev->entity));
            if (e && e->kind == SM_KIND_ARTICLE) n += (size_t)snprintf(r->line + n, sizeof r->line - n, ",\"art\":%d", ev->entity);
            n += (size_t)snprintf(r->line + n, sizeof r->line - n, ",\"id\":%u,\"file\":%u,\"idx\":%u", a[BGFX_ID], a[BGFX_ID] >> 16, a[BGFX_ID] & 0xFFFF);
            if (ev->kind != 0x1115 && ev->nargs >= BGFX_SCALE + 1)
                n += (size_t)snprintf(r->line + n, sizeof r->line - n,
                                      ",\"node\":%d,\"pos\":[%.9g,%.9g,%.9g],\"rot\":[%.9g,%.9g,%.9g],\"scale\":%.9g,\"flags\":%u", (s32)a[BGFX_BONE],
                                      fx_f(a[BGFX_POS]), fx_f(a[BGFX_POS + 1]), fx_f(a[BGFX_POS + 2]), fx_f(a[BGFX_ROT]), fx_f(a[BGFX_ROT + 1]),
                                      fx_f(a[BGFX_ROT + 2]), fx_f(a[BGFX_SCALE]), a[BGFX_FLAGS]);
            snprintf(r->line + n, sizeof r->line - n, ",\"script\":true}\n");
        }
    }
    if (s_sfx_sim) sfx_emit(user, ev);
}

// A hit's victim-side effects (BRAWL_EV_HIT_FX, brawl_hitfx.h) as the game's request rows: the hit spark (gfx1102), the body script
// (reqCommon) and its repeated body effect (gfx1101, bone -2), the shake and the camera quake. Rotations in radians, as the probe logs them.
static void fx_hitfx(const World *w, const SimEvent *ev)
{
    BrawlHitPlan pl;
    brawl_hitfx_plan(ev->args, ev->tick * 7u + (u32)ev->entity, &pl);
    const u32 *a = ev->args;
    const s32 port = entity_port(w, ev->entity);
    u32 n = (a[BHF_FLAGS] & BHF_F_WEAPON) ? 10u : 0u;   // (a second hit of the tick on the same victim keeps its own rows)
    for (u32 i = 0; i < pl.nspawn; i++) {
        FxRec *r = fx_rec((long)ev->tick, ev->entity, 2000 + n++);
        if (r)
            snprintf(r->line, sizeof r->line,
                     "{\"tick\":%u,\"game_frame\":%u,\"fn\":\"gfx1102\",\"owner\":%d,\"id\":%u,\"file\":%u,\"idx\":%u,\"pos\":[%.9g,%.9g,%.9g],"
                     "\"rot\":[%.9g,%.9g,%.9g],\"scale\":%.9g,\"from\":\"hitfx\",\"script\":false}\n",
                     ev->tick, ev->tick + 3, port, pl.spawn[i].id, pl.spawn[i].id >> 16, pl.spawn[i].id & 0xFFFF, fx_f(a[BHF_POS]), fx_f(a[BHF_POS + 1]),
                     fx_f(a[BHF_POS + 2]), pl.spawn[i].rot[0], pl.spawn[i].rot[1], pl.spawn[i].rot[2], pl.spawn[i].scale);
    }
    if (pl.body_id) {
        // (a new body script replaces the victim's running one: the earlier hit's later spawns never happen)
        for (int i = 0; i < s_nfxr; i++)
            if (s_fxr[i].entity == ev->entity && s_fxr[i].seq > 2100 && s_fxr[i].seq < 2200 && s_fxr[i].tick >= (long)ev->tick) s_fxr[i].line[0] = 0;
        FxRec *r = fx_rec((long)ev->tick, ev->entity, 2100);
        if (r)
            snprintf(r->line, sizeof r->line, "{\"tick\":%u,\"game_frame\":%u,\"fn\":\"reqCommon\",\"owner\":%d,\"r\":[%u,3],\"script\":false}\n", ev->tick,
                     ev->tick + 3, port, pl.body_index);
        for (u32 k = 0; k < pl.body_count; k++) {
            r = fx_rec((long)(ev->tick + k * pl.body_period), ev->entity, 2101 + k);
            if (r)
                snprintf(r->line, sizeof r->line,
                         "{\"tick\":%u,\"game_frame\":%u,\"fn\":\"gfx1101\",\"owner\":%d,\"id\":%u,\"file\":0,\"idx\":%u,\"node\":-2,\"pos\":[0,0,0],"
                         "\"rot\":[0,0,0],\"scale\":1,\"from\":\"hitfx\",\"script\":true}\n", ev->tick + k * pl.body_period, ev->tick + k * pl.body_period + 3, port,
                         pl.body_id, pl.body_id);
        }
    } else if (!(a[BHF_FLAGS] & BHF_F_NOREACT)) {
        // (setupDamageStatusNormal's script 2 has no body effect and replaces the victim's running one: the throw's launch ends the throw hit's)
        if (!(a[BHF_FLAGS] & BHF_F_WEAPON))
            for (int i = 0; i < s_nfxr; i++)
                if (s_fxr[i].entity == ev->entity && s_fxr[i].seq > 2100 && s_fxr[i].seq < 2200 && s_fxr[i].tick >= (long)ev->tick) s_fxr[i].line[0] = 0;
        FxRec *r = fx_rec((long)ev->tick, ev->entity, 2100);
        if (r)
            snprintf(r->line, sizeof r->line, "{\"tick\":%u,\"game_frame\":%u,\"fn\":\"reqCommon\",\"owner\":%d,\"r\":[2,3],\"script\":false}\n", ev->tick,
                     ev->tick + 3, port);
    }
    if (pl.shake) {
        FxRec *r = fx_rec((long)ev->tick, ev->entity, 2200);
        if (r)
            snprintf(r->line, sizeof r->line, "{\"tick\":%u,\"game_frame\":%u,\"fn\":\"shakeReq\",\"owner\":%d,\"r\":[%u,%u],\"script\":false}\n", ev->tick,
                     ev->tick + 3, port, (a[BHF_FLAGS] & BHF_F_VICTIM_AIR) ? 0u : 1u, pl.shake);   // kind: ftDamageEffectorImpl::reqShake (a2 = the victim's situation, 0 on the ground)
    }
    for (u32 q = 0; q < (pl.quake ? 1u : 0u); q++) {
        FxRec *r = fx_rec((long)ev->tick, ev->entity, 2300);
        if (r)
            snprintf(r->line, sizeof r->line, "{\"tick\":%u,\"game_frame\":%u,\"fn\":\"cmReqQuake\",\"owner\":-1,\"r\":[%u],\"script\":false}\n", ev->tick,
                     ev->tick + 3, pl.quake);
    }
}

static int cmp_fxr(const void *a, const void *b)
{
    const FxRec *x = a, *y = b;
    if (x->tick != y->tick) return x->tick < y->tick ? -1 : 1;
    if (x->entity != y->entity) return x->entity < y->entity ? -1 : 1;
    return x->seq < y->seq ? -1 : x->seq > y->seq;
}

static void write_fx(void)
{
    FILE *f = fopen(s_fx_path, "w");
    if (!f) die("cannot write --fx-out");
    qsort(s_fxr, (size_t)s_nfxr, sizeof *s_fxr, cmp_fxr);
    for (int i = 0; i < s_nfxr; i++) fputs(s_fxr[i].line, f);
    fclose(f);
}

static bool sound_kind(u32 k)
{
    return (k >= BRAWL_EV_SFX && k <= BRAWL_EV_HIT_SFX) || (k >= 0x0A00 && k <= 0x0A0A) || brawl_voice_list(k) >= 0;
}

static void sfx_emit(void *user, const SimEvent *ev)
{
    (void)user;
    if (!sound_kind(ev->kind)) return;
    long t = (long)(s32)ev->tick;
    for (int i = s_nsfx - 1; i >= 0 && s_sfx[i].tick >= t; i--)
        if (s_sfx[i].tick == t && s_sfx[i].ev.entity == ev->entity && s_sfx[i].ev.seq == ev->seq) {
            s_sfx[i].ev = *ev;   // a resim's re-emission
            au_cause_from_world(&s_sfx_sim->world, ev, &s_sfx[i].why);
            return;
        }
    if (s_nsfx == MAX_SFX) return;
    s_sfx[s_nsfx++] = (SfxRec){ t, entity_port(&s_sfx_sim->world, ev->entity), *ev, { 0 } };
    au_cause_from_world(&s_sfx_sim->world, ev, &s_sfx[s_nsfx - 1].why);   // (what started it, for the sounds\' labels: au_label.h)
}

static int cmp_sfx(const void *a, const void *b)
{
    const SfxRec *x = a, *y = b;
    if (x->tick != y->tick) return x->tick < y->tick ? -1 : 1;
    if (x->ev.entity != y->ev.entity) return x->ev.entity < y->ev.entity ? -1 : 1;
    return x->ev.seq < y->ev.seq ? -1 : x->ev.seq > y->ev.seq;
}

static void audio_setup(AuSetup *st)
{
    memset(st, 0, sizeof *st);
    st->stage = -1;
    for (int i = 0; i < AU_SETUP_FIGHTERS; i++) st->fighter_kinds[i] = -1;
    for (int p = 0; p < 4; p++)
        if (s_name[p][0]) st->fighter_kinds[st->nfighters++] = brawl_kind_from_name(s_name[p]);
    st->music = true;
    st->stage_name = s_stage;
}

// Render the recorded events tick by tick (each final at once: a plain run has no rollback).
// The sounds' labels (au_label.h): the cause each event had as the sim emitted it, for the render after the run
static const SfxRec *s_label_cur;
static bool label_src(void *u, const SimEvent *ev, AuCauseRaw *out)
{
    (void)u;
    if (!s_label_cur || s_label_cur->ev.entity != ev->entity || s_label_cur->ev.seq != ev->seq || s_label_cur->ev.tick != ev->tick) return false;
    *out = s_label_cur->why;
    return true;
}

static void write_wav(const char *path, long ticks)
{
    au_label_set_source(label_src, NULL);
    AuSetup st;
    audio_setup(&st);
    static AuMixer mix;
    au_mix_init(&mix);
    BrawlAudio *ba = brawl_audio_create(&mix, &st);
    if (!ba) die("no Brawl sound data");
    AuGame g = brawl_audio_game(ba);
    qsort(s_sfx, (size_t)s_nsfx, sizeof *s_sfx, cmp_sfx);
    const u32 per = AU_RATE / 60;
    u32 total = (u32)(ticks + 1) * per;
    f32 *out = calloc((size_t)total * 2, sizeof(f32));
    int k = 0;
    u32 counts[5] = { 0 };
    for (long t = -1; t < ticks; t++) {
        for (; k < s_nsfx && s_sfx[k].tick <= t; k++) {
            const SimEvent *ev = &s_sfx[k].ev;
            if (!g.want(g.self, ev)) continue;
            counts[ev->kind >= BRAWL_EV_SFX && ev->kind <= BRAWL_EV_HIT_SFX ? ev->kind - BRAWL_EV_SFX : 4]++;
            FxInst fi;
            memset(&fi, 0, sizeof fi);
            fi.alive = fi.confirmed = fi.final = 1;
            fi.tick = (u64)(s_sfx[k].tick + 1);
            fi.ev = *ev;
            s_label_cur = &s_sfx[k];
            g.spawn(g.self, &fi);
            g.final(g.self, &fi);
        }
        // positional pan: each entity's x over a 240-unit-wide view centred on 0 (a rough, fixed camera)
        for (s32 i = 0; i < SFX_ENTS; i++) {
            bool known = t >= 0 && t < MAX_TICKS && s_ent_known[t][i];
            au_mix_set_entity_x(&mix, i, known ? s_ent_x[t][i] / 120.0F : 0.0F, known);
        }
        au_mix_render(&mix, out + 2 * (size_t)(t + 1) * per, per);
    }
    if (!au_wav_write_f32(path, out, total, 2, AU_RATE)) die("cannot write --wav-out");
    // the mix's loudness per second, its peak, the safety counters
    f32 peak = 0.0F;
    fprintf(stderr, "brawlsim: events sfx %u stop %u voice %u hit %u raw %u; voices started %u (stolen %u, refused %u)\n",
            counts[0], counts[1], counts[2], counts[3], counts[4], mix.started, mix.stolen, mix.refused);
    fprintf(stderr, "brawlsim: rms/s:");
    for (u32 s0 = 0; s0 < total; s0 += AU_RATE) {
        f64 sq = 0.0;
        u32 n = total - s0 < AU_RATE ? total - s0 : AU_RATE;
        for (u32 i = 0; i < 2 * n; i++) {
            f32 v = out[2 * (size_t)s0 + i];
            sq += (f64)v * v;
            if (fabsf(v) > peak) peak = fabsf(v);
        }
        fprintf(stderr, " %.4f", n ? sqrt(sq / (2.0 * n)) : 0.0);
    }
    fprintf(stderr, "\nbrawlsim: peak %.4f, faults %u, trips %u, limited frames %llu\n", peak, mix.faults, mix.trips,
            (unsigned long long)mix.limited_frames);
    free(out);
    brawl_audio_live_loops(ba, stderr);   // (a loop still playing at the end: a missing stop, or an owner still in its status)
    brawl_audio_destroy(ba);
}

static void write_sfx(const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) die("cannot open --sfx-out");
    AuSetup st;
    audio_setup(&st);
    static AuMixer mix;
    au_mix_init(&mix);
    BrawlAudio *ba = brawl_audio_create(&mix, &st);   // (NULL without the sound data: ids stay unresolved)
    qsort(s_sfx, (size_t)s_nsfx, sizeof *s_sfx, cmp_sfx);
    for (int i = 0; i < s_nsfx; i++) {
        const SfxRec *r = &s_sfx[i];
        const u32 *a = r->ev.args;
        fprintf(f, "{\"tick\":%ld,\"port\":%d,\"entity\":%d", r->tick, r->port, r->ev.entity);
        s32 id = -1;
        switch (r->ev.kind) {
        case BRAWL_EV_SFX:
            id = (s32)a[BSFX_ID];
            fprintf(f, ",\"type\":\"play\",\"event\":\"%04X\",\"flags\":%u,\"motion\":%d,\"status\":%d", a[BSFX_EVENT],
                    a[BSFX_FLAGS], (s32)a[BSFX_MOTION], (s32)a[BSFX_STATUS]);
            break;
        case BRAWL_EV_SFX_STOP:
            fprintf(f, ",\"type\":\"stop\",\"mode\":%u,\"arg\":%d", a[0], (s32)a[1]);
            break;
        case BRAWL_EV_VOICE:
            id = brawl_audio_voice_event_id(ba, (s32)a[2], a[0], a[1], a[3]);
            fprintf(f, ",\"type\":\"voice\",\"event\":\"%04X\",\"list\":%u,\"roll\":%u", a[3], a[0], a[1]);
            break;
        case BRAWL_EV_HIT_SFX:
            id = brawl_audio_hit_event_id(ba, a, r->ev.nargs);
            fprintf(f, ",\"type\":\"hit\",\"sound\":%u,\"level\":%u,\"attacker\":%d", a[0], a[1], (s32)a[2]);
            break;
        default:
            if (r->ev.nargs >= 4 && r->ev.kind != 0x0A03) id = (s32)a[3];
            fprintf(f, ",\"type\":\"raw\",\"event\":\"%04X\"", r->ev.kind);
            break;
        }
        const char *nm = id >= 0 ? brawl_audio_sound_name(ba, id) : NULL;
        if (id >= 0 || r->ev.kind == BRAWL_EV_VOICE) fprintf(f, ",\"id\":%d,\"name\":\"%s\"", id, nm ? nm : "");
        fputs("}\n", f);
    }
    brawl_audio_destroy(ba);
    fclose(f);
}

// --- harness hooks --------------------------------------------------------------------------------

static Entity *port_entity(World *w, int port)
{
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].fighter.port == port) return &w->entities[i];
    return NULL;
}

static Entity *spawn(World *w, int port, long tick, bool mid_frame)
{
    const Json *f0 = traced_fighter(tick, port);
    Vec3 pos = jvec3(json_get(f0, "pos"));
    s32 facing = json_num(json_get(f0, "facing"), 1) < 0 ? -1 : 1;
    Entity *e = brawl_spawn_entry_at(w, s_chr[port], port, pos, facing, mid_frame, s_slot[port]);
    if (!e) die("fighter not supported yet");
    if (s_body_chr[port][0] >= 0) {   // the player's other forms sleep beside it (the game creates a player's fighters together: sim_start_match)
        player_add_body(w, e, SM_BODY_LEADER);
        SmBodySpec b[2];
        u32 nb = brawl_bodies(brawl_char(w, e)->base.kind, b, 2);
        for (u32 k = 0; k < nb && k < 2; k++) {
            // (Nana starts on Popo's spot and plays her Entry there, like him)
            Entity *be = b[k].role == SM_BODY_PARTNER ? brawl_spawn_entry_at(w, (CharId)s_body_chr[port][k], port, pos, facing, mid_frame, s_body_slot[port][k])
                                                      : brawl_spawn_fighter_at(w, (CharId)s_body_chr[port][k], port, pos, facing, s_body_slot[port][k]);
            if (!be) die("a fighter's other form could not be made");
            player_add_body(w, be, (SmBodyRole)b[k].role);
            if (b[k].role == SM_BODY_FORM) be->kind = SM_KIND_DORMANT;
        }
    }
    return e;
}

static void prepare(Sim *s, long t, void *user)
{
    (void)user;
    World *w = &s->world;
    w->tick = (u32)t;
    if (t == 0) {   // the Trainer's ball of the match's start: where the player's first Pokemon will enter, from tick 0 (the Pokemon's own record begins with its Entry)
        for (int p = 0; p < 4; p++) {
            if (s_body_chr[p][0] < 0 || !s_name[p] || !brawl_is_pokemon(brawl_kind_from_name(s_name[p]))) continue;
            const Json *f0 = traced_fighter(s_first[p], p);
            if (f0) brawl_poke_start_ball(w, p, jvec3(json_get(f0, "pos")));
        }
    }
    for (int p = 0; p < 4; p++)
        if (s_first[p] == t && t > 0 && !port_entity(w, p)) spawn(w, p, t, true);
    bool enabled = s_go >= 0 && t >= s_go;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER) continue;
        if (e->fighter.role != SM_BODY_PARTNER) e->input.raw = s_held[t][e->fighter.port];   // (a partner plays what the follow gives her: players_follow_step)
        brawl_ext(e)->input_enabled = enabled;
        int port = e->fighter.port;
        for (int k = 0; k < s_npct; k++) {
            // a fighter on the first record already existed when tick 0 started (it was created
            // the tick before); a later one is created during its first traced tick
            long first = s_first[port] == 0 ? 0 : s_first[port] + 1;
            long at = s_pct[k].tick > first ? s_pct[k].tick : first;
            if (s_pct[k].port == port && at == t) e->fighter.percent = s_pct[k].value;
        }
    }
}

static void rewind_feed(Sim *s, long t, void *user)
{
    (void)s, (void)t, (void)user;
    s_rng_tick = -1;
    memset(s_rng_used, 0, sizeof s_rng_used);
}

// --cam-out: our match camera (engine/render/brawl_camera.h, fed by brawl_cam.h) over our own sim's fighters, one row a tick, the
// counterpart of the Dolphin probe's BRAWL_PROBE_CAM sidecar (tools/camdiff.py compares the two).
static FILE *s_cam_f;
static BrawlCam s_cam;
static BrawlCamFeed s_cam_feed;

static void cam_tick(long t, const World *w)
{
    BrawlCamStage st;
    BrawlCamSubject sub[BCAM_MAX_SUBJECTS];
    if (!s_cam_f || !brawl_cam_stage(w, &st)) return;
    s32 n = brawl_cam_subjects(w, &s_cam_feed, sub, BCAM_MAX_SUBJECTS);
    brawl_cam_step(&s_cam, &st, sub, n, t < BRAWL_CAM_START_TICK);
    BrawlCamPose p = brawl_cam_pose(&s_cam);
    fprintf(s_cam_f, "{\"tick\":%ld,\"eye\":[%.9g,%.9g,%.9g],\"at\":[%.9g,%.9g,%.9g],\"fov\":%.9g,\"n\":%d,\"box\":[%.9g,%.9g,%.9g,%.9g],"
            "\"eye_t\":[%.9g,%.9g,%.9g],\"at_t\":[%.9g,%.9g,%.9g],\"sub\":[", t, p.eye.x, p.eye.y, p.eye.z, p.at.x, p.at.y, p.at.z, p.fovy_deg, s_cam.nshown,
            s_cam.box[0], s_cam.box[1], s_cam.box[2], s_cam.box[3], s_cam.eye_target[0], s_cam.eye_target[1], s_cam.eye_target[2],
            s_cam.at_target[0], s_cam.at_target[1], s_cam.at_target[2]);
    int k = 0;
    for (int i = 0; i < n; i++)
        for (int q = 0; q < BCAM_MAX_SUBJECTS; q++)
            if (s_cam.sub[q].used && s_cam.sub[q].id == sub[i].id)
                fprintf(s_cam_f, "%s[%u,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g]", k++ ? "," : "", sub[i].id, sub[i].pos.x, sub[i].pos.y, s_cam.sub[q].cur[0], s_cam.sub[q].cur[1],
                        s_cam.sub[q].cur[2], s_cam.sub[q].cur[3]);
    fputs("]}\n", s_cam_f);
}

static void write_tick(const Sim *s, long t, FILE *out, void *user)
{
    (void)user;
    const World *w = &s->world;
    life_tick(t, w);
    cam_tick(t, w);
    for (s32 i = 0; s_sfx_sim && t >= 0 && t < MAX_TICKS && i < SFX_ENTS; i++) {
        s_ent_known[t][i] = i < w->nentities && w->entities[i].kind != SM_KIND_NONE;
        s_ent_x[t][i] = s_ent_known[t][i] ? w->entities[i].posture.pos.x : 0.0F;
    }
    fprintf(out, "{\"tick\":%ld,\"game\":\"brawl\"", t);
    if (s_hits) brawl_trace_events(w, out);
    brawl_trace_items(w, out);
    brawl_gimmick_trace(w, out);   // (Green Hill's pieces, Hanenbow's leaves: brawl_gimmick.h)
    fputs(",\"fighters\":[", out);
    int n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        if (w->entities[i].kind != SM_KIND_FIGHTER) continue;
        if (n++) fputc(',', out);
        if (s_hits) brawl_trace_fighter_hits(w, &w->entities[i], out);
        else entity_game(w, &w->entities[i])->trace_fighter(w, &w->entities[i], out);
    }
    fputs("]", out);
    brawl_trace_trainer(w, out);
    fputs("}\n", out);
}

int main(int argc, char **argv)
{
    const char *iso = NULL, *inputs = NULL, *trace = NULL, *outp = NULL, *sfx_out = NULL, *wav_out = NULL, *fx_out = NULL, *life_out = NULL, *cam_out = NULL;
    long ticks = 0;
    bool dump_ic = false, dump_art = false;
    HarnessOpts ho = { 0 };
    for (int i = 1; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;   // --cache-dir DIR, --no-cache (sm_cache.h)
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--inputs") && i + 1 < argc) inputs = argv[++i];
        else if (!strcmp(argv[i], "--trace") && i + 1 < argc) trace = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) outp = argv[++i];
        else if (!strcmp(argv[i], "--ticks") && i + 1 < argc) ticks = atol(argv[++i]);
        else if (!strcmp(argv[i], "--feed") && i + 1 < argc) {
            i++;
            if (!strcmp(argv[i], "collide")) s_feed_collide = true;
            else if (!strcmp(argv[i], "hits")) s_feed_hits = true;
            else die("--feed collide|hits");
        }
        else if (!strcmp(argv[i], "--dump-ic")) dump_ic = true;
        else if (!strcmp(argv[i], "--dump-art")) dump_art = true;
        else if (!strcmp(argv[i], "--sfx-out") && i + 1 < argc) sfx_out = argv[++i];
        else if (!strcmp(argv[i], "--wav-out") && i + 1 < argc) wav_out = argv[++i];
        else if (!strcmp(argv[i], "--fx-out") && i + 1 < argc) fx_out = argv[++i];
        else if (!strcmp(argv[i], "--fx-life-out") && i + 1 < argc) life_out = argv[++i];
        else if (!strcmp(argv[i], "--cam-out") && i + 1 < argc) cam_out = argv[++i];
        else if (harness_arg(&ho, argc, argv, &i)) continue;
        else die("usage: brawlsim --iso ISO --inputs SCRIPT --trace EXPECTED [--feed collide|hits]... [--out OUT] [--ticks N] [--dump-ic] "
                 "[--sfx-out SFX.jsonl] [--wav-out MIX.wav] [--fx-out FX.jsonl] [--fx-life-out LIFE.jsonl] [--cam-out CAM.jsonl] " HARNESS_USAGE);
    }
    if (!iso || !inputs || !trace) die("--iso, --inputs and --trace are required");
    char err[256];
    if (brawl_open(iso, err, sizeof err)) die(err);
    load_script(inputs);
    load_trace(trace);
    if (!s_ntrace) die("empty trace");
    if (!ticks || ticks > s_ntrace) ticks = s_ntrace;
    build_inputs(ticks);
    scan_flow();

    MatchAssets *assets = malloc(sizeof *assets);
    match_assets_init(assets);
    if (brawl_match_begin(assets, err, sizeof err)) die(err);
    s32 nfighters = 0;
    for (int port = 0; port < 4; port++) {
        if (!s_name[port][0]) continue;
        s32 id = -1;
        for (int q = 0; q < port; q++)
            if (s_name[q][0] && !strcmp(s_name[q], s_name[port])) id = (s32)s_chr[q];
        if (id < 0) id = brawl_match_add_char(assets, s_name[port]);
        if (id < 0) die("fighter could not be loaded");
        s_chr[port] = (CharId)id;
        {   // a player's other forms (brawl_players.c): Zelda <-> Sheik, the Pokemon Trainer's three
            SmBodySpec b[2];
            u32 nb = s_solo[port] ? 0 : brawl_bodies(brawl_kind_from_name(s_name[port]), b, 2);
            for (u32 k = 0; k < nb; k++) {
                const char *nm = NULL;
                for (int fi = 0; fi < BRAWL_NFIGHTERS; fi++)
                    if (kBrawlFighters[fi].kind == b[k].kind) nm = kBrawlFighters[fi].name;
                s32 bid = nm ? brawl_match_add_char(assets, nm) : -1;
                if (bid < 0) die("a fighter's other form could not be loaded");
                s_body_chr[port][k] = bid;
                nfighters++;
            }
        }
        if (s_first[port] < 0) die("a scripted fighter never appears in the trace");
        nfighters++;
    }
    if (brawl_match_set_stage(assets, s_stage, err, sizeof err)) die(err);
    brawl_match_end(assets);

    static Sim sim;
    sim_init(&sim, assets, 0, nfighters + BRAWL_ARTICLE_SLOTS);
    World *w = &sim.world;
    OracleSource src = { oracle_get, w };
    sim.oracle = &src;
    if (sfx_out || wav_out) s_sfx_sim = &sim;
    if (cam_out) {
        s_cam_f = fopen(cam_out, "w");
        if (!s_cam_f) die("cannot write --cam-out");
        brawl_cam_reset(&s_cam);
        brawl_cam_feed_reset(&s_cam_feed);
    }
    if (fx_out) {
        s_fxr = calloc(MAX_FXR, sizeof *s_fxr);
        s_fx_path = fx_out;
        s_fx_sim = &sim;
    }
    if (life_out) {   // our effects' lifetimes (see life_row)
        s_life_f = fopen(life_out, "w");
        if (!s_life_f) die("cannot write --fx-life-out");
        s_fx_sim = &sim;
        VfxGpu gpu;
        memset(&gpu, 0, sizeof gpu);
        gpu.model_create = life_model_create, gpu.model_destroy = life_model_destroy;
        BrawlVfxSetup vs;
        memset(&vs, 0, sizeof vs);
        s_life = brawl_vfx_create(&vs, &gpu);
        if (!s_life) die("--fx-life-out needs the disc (brawl_fs)");
        s_life_g = brawl_vfx_game(s_life);
        brawl_vfx_set_trace(s_life, life_row, NULL);
        if (!s_fxr) s_fxr = calloc(MAX_FXR, sizeof *s_fxr);   // (fx_emit is the sink; the plan rows are not written without --fx-out)
    }
    if (s_sfx_sim || s_fxr) sim.events = (SimEventSink){ s_fxr ? fx_emit : sfx_emit, NULL };

    // Fighters on the first record were created during the tick before it: their entrance has
    // run one animation frame.
    // (every fighter keeps its place in the slots, in front of the articles: Zero Suit Samus's entrance makes eight at once, before a later
    // fighter enters)
    for (int port = 0; port < 4; port++) {
        if (!s_name[port][0]) continue;
        Entity *hold = world_spawn(w, SM_KIND_NONE, &kBrawlGame);
        if (hold) s_slot[port] = (s32)entity_index(w, hold);
        for (int k = 0; k < 2; k++)
            if (s_body_chr[port][k] >= 0 && (hold = world_spawn(w, SM_KIND_NONE, &kBrawlGame))) s_body_slot[port][k] = (s32)entity_index(w, hold);   // (right after its leader's)
    }
    for (int port = 0; port < 4; port++) {
        if (!s_name[port][0] || s_first[port] != 0) continue;
        w->tick = (u32)-1;
        spawn(w, port, 0, true);
    }
    // (then the entrance's first frame, once every slot is taken: the entrance armor an entering fighter makes must not take another's)
    for (int port = 0; port < 4; port++) {
        for (s32 i = 0; i < w->nentities && s_name[port][0] && s_first[port] == 0; i++) {   // (a player's bodies each)
            Entity *e = &w->entities[i];
            if (e->kind != SM_KIND_FIGHTER || e->fighter.port != port) continue;
            w->tick = (u32)-1;
            brawl_advance_created(w, e);
        }
    }

    if (dump_ic) {   // the IC-Basic values the first fighter reads (to compare with the game's)
        Entity *e = &w->entities[0];
        for (s32 ic = 2002; ic < 2042; ic++) fprintf(stderr, "IC %d = %.9g\n", ic, brawl_ic_basic_f(w, e, ic));
        for (s32 ic = 22001; ic < 22006; ic++) fprintf(stderr, "IC %d = %d\n", ic, brawl_ic_basic_i(w, e, ic));
        for (s32 ic = 3117; ic < 3240; ic++) fprintf(stderr, "IC %d = %.9g\n", ic, brawl_ic_basic_f(w, e, ic));   // (to 3240: the walls')
        for (s32 ic = 23030; ic < 23171; ic++) fprintf(stderr, "IC %d = %d\n", ic, brawl_ic_basic_i(w, e, ic));
        for (s32 ic = 3240; ic < 3260; ic++) fprintf(stderr, "IC %d = %.9g\n", ic, brawl_ic_basic_f(w, e, ic));   // (the shield's)
        for (s32 ic = 3000; ic < 3117; ic++) fprintf(stderr, "IC %d = %.9g\n", ic, brawl_ic_basic_f(w, e, ic));
        for (s32 ic = 3380; ic < 3430; ic++) fprintf(stderr, "IC %d = %.9g\n", ic, brawl_ic_basic_f(w, e, ic));   // (Kirby's and Dedede's inhale)
        for (s32 ic = 23000; ic < 23030; ic++) fprintf(stderr, "IC %d = %d\n", ic, brawl_ic_basic_i(w, e, ic));
        for (s32 ic = 4000; ic < 4048; ic++) fprintf(stderr, "IC %d = %.9g\n", ic, brawl_ic_basic_f(w, e, ic));   // (the fighter's own)
        for (s32 ic = 24000; ic < 24008; ic++) fprintf(stderr, "IC %d = %d\n", ic, brawl_ic_basic_i(w, e, ic));
    }
    if (dump_art) {   // each fighter's articles: constants, action entry scripts and subaction main scripts (to stderr)
        for (int port = 0; port < 4; port++) {
            if (!s_name[port][0] || w->entities[port].kind != SM_KIND_FIGHTER) continue;
            const BrawlChar *c = brawl_char(w, &w->entities[port]);
            for (u32 i = 0; c && i < c->narticles; i++) {
                const BrawlArticleDef *d = &c->art[i];
                fprintf(stderr, "== %s article %u: wn_kind %d id %d bone %d, %u model bones, clips %u %u %u %u, floats", c->base.name, i,
                        d->wn_kind, d->id, d->bone, d->nbones, d->clip[0], d->clip[1], d->clip[2], d->clip[3]);
                for (u32 k = 0; k < d->npf; k++) fprintf(stderr, " %.9g", d->pf[k]);
                fprintf(stderr, ", ints");
                for (u32 k = 0; k < d->npi; k++) fprintf(stderr, " %d", d->pi[k]);
                fprintf(stderr, ", block");
                for (u32 k = 0; k < d->nblk; k++) {   // (the raw words of the constants block: hex and as a float)
                    f32 fv;
                    memcpy(&fv, &d->blk[k], 4);
                    fprintf(stderr, " %x/%.9g", d->blk[k], fv);
                }
                fprintf(stderr, "\n");
                for (u32 k = 0; k < d->nactions; k++) {
                    fprintf(stderr, "-- action %u (status data %08x %08x %08x %08x)\n", k, d->status_data[k][0],
                            d->status_data[k][1], d->status_data[k][2], d->status_data[k][3]);
                    if (d->action[k]) brawl_script_dump(stderr, world_script(w, d->action[k]));
                }
                for (u32 k = 0; k < d->nsubs; k++) {
                    fprintf(stderr, "-- subaction %u (flags %02x)\n", k, d->sub_flags[k]);
                    if (d->sub_main[k]) brawl_script_dump(stderr, world_script(w, d->sub_main[k]));
                }
            }
        }
    }
    FILE *out = outp ? fopen(outp, "w") : stdout;
    if (!out) die("cannot open output");
    HarnessHooks hooks = { prepare, rewind_feed, write_tick, NULL };
    int rc = harness_run(&sim, &hooks, &ho, ticks, out);
    if (out != stdout) fclose(out);
    if (wav_out) write_wav(wav_out, ticks);
    if (sfx_out) write_sfx(sfx_out);
    if (s_life) {
        brawl_vfx_trace_live(s_life);
        fclose(s_life_f);
    }
    if (s_fxr && s_fx_path) write_fx();
    if (s_cam_f) fclose(s_cam_f);
    return rc;
}
