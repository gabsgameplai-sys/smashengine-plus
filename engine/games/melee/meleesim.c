// meleesim — run Melee fighters on the core from a probe input script and write a trace in the
// probe's format (probes/TRACE.md), for comparison with tools/tracediff.py.
//
//   meleesim --iso ISO --inputs SCRIPT --trace EXPECTED.jsonl [--feed collide|hits] [--out OUT] [--ticks N]
//            [--sfx-out SFX.jsonl] [--wav-out MIX.wav] [harness options, sm_harness.h]
//
// The expected trace (from probes/dolphin) supplies what the engine doesn't simulate yet:
//   - the fighters (the script's `fighters` line) and their spawn point: the first record is
//     the state after the first tick, which starts in Fall, so the spawn point is that position
//     less the first tick's velocity;
//   - the match flow: control unlocks when the game's match clock starts (x.melee.match_frame);
//   - gameplay RNG draws (oracle points rng.*, ARCHITECTURE §4.6), matched by call site;
//   - with --feed hits, each tick's hit contacts (hit, shield and clank events), so the hit
//     resolution is tested apart from detection and the skeleton it needs;
//   - with --feed collide, each tick's collision result (ARCHITECTURE §5.1 oracle feeding), so
//     states and physics are tested apart from the collision resolver.
// --partner MASK gives each port in MASK a partner copy of its fighter that follows it as Nana follows
// Popo (the double-fruit testbed, ARCHITECTURE §2.9); the trace has no record of it, so a run is
// checked for its rollback and snapshot identity, not against the trace.
// A player's other fighters (the Ice Climbers' Nana, the sleeping half of Zelda/Sheik) are created
// with it (melee_bodies); the trace's records are matched by port and x.melee.sub.
// --sfx-out writes the sound events the sim emitted (melee_sound.h), one JSON line each, in the
// probe's tick numbering: plays with their id (a footstep's resolved as the frontend's audio does,
// melee_audio.c), stops, and the music's roll. tools/sfxdiff.py compares them with a trace's "sfx"
// (probes/TRACE.md §2.5). A resim's re-emission replaces the event it repeats (the same key).
// --wav-out renders those events through Melee's sound (melee_audio.c) and the shared mixer into a
// 48 kHz WAV, one sixtieth of a second per tick from the first event (the music included), for a
// rough comparison with Dolphin's own mix (run_probe.py --dump-audio, tools/sfxwavcmp.py).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_label.h"
#include "au_wav.h"
#include "melee_audio.h"
#include "melee_env.h"
#include "melee_game.h"
#include "melee_ground.h"
#include "melee_effect.h"
#include "melee_itco.h"
#include "melee_sound.h"
#include "melee_stage.h"
#include "sm_harness.h"
#include "sm_json.h"
#include "sm_cache.h"
#include "sm_player.h"
#include "meleesim_embed.h"

#define MAX_TICKS 20000
#define MAX_EVENTS 4096

typedef struct { long tick; int port; u32 buttons; int sx, sy, cx, cy, la, ra; } InputEvent;

// Harness state: the test's inputs and the expected trace it feeds from. Not sim state.
static Json *s_trace[MAX_TICKS];
static long s_ntrace;
static InputEvent s_ev[MAX_EVENTS];
static int s_nev;
static s32 s_kind[4] = { -1, -1, -1, -1 };
static char s_stage[32] = "last";
static bool s_entry = true;                  // no `skip_entry` line: the fighters play the match start's entrance (melee_entry.c)
static bool s_feed_collide, s_feed_hits;
static bool s_hits;                          // the expected trace has hit fields: print ours
static u32 s_partner;                        // --partner MASK: these ports get a partner copy (the double-fruit testbed)
typedef struct { long tick; int port; f32 value; } PercentEvent;
static PercentEvent s_pct[64];
static int s_npct;
static InputRaw s_held[MAX_TICKS][4];   // each tick's inputs, held until changed

static void die(const char *msg) { fprintf(stderr, "meleesim: %s\n", msg); exit(1); }

static u32 parse_buttons(const char *s)
{
    u32 b = 0;
    if (!strcmp(s, "-")) return 0;
    for (; *s; s++) switch (*s) {
        case 'A': b |= SM_BTN_A; break; case 'B': b |= SM_BTN_B; break; case 'X': b |= SM_BTN_X; break;
        case 'Y': b |= SM_BTN_Y; break; case 'Z': b |= SM_BTN_Z; break; case 'R': b |= SM_BTN_R; break;
        case 'L': b |= SM_BTN_L; break; case 'S': b |= SM_BTN_START; break;
        case 'u': b |= SM_BTN_DU; break; case 'd': b |= SM_BTN_DD; break;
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
            for (int i = 1; i < n && i <= 4; i++) s_kind[i - 1] = strcmp(tok[i], "-") ? melee_kind_from_name(tok[i]) : -1;
        } else if (!strcmp(tok[0], "percent") && n >= 3 && s_npct < SM_ARRAY_COUNT(s_pct)) {
            s_pct[s_npct++] = (PercentEvent){ n >= 4 ? atol(tok[3]) : 0, atoi(tok[1]), (f32)atof(tok[2]) };
        } else if (!strcmp(tok[0], "stage") && n > 1) {
            snprintf(s_stage, sizeof s_stage, "%s", tok[1]);
        } else if (!strcmp(tok[0], "skip_entry")) {
            s_entry = false;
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

// A port's fighter `sub` (x.melee.sub: 0 the player's first, 1 Nana or the other half of Zelda/Sheik)
static const Json *traced_body(long tick, int port, int sub)
{
    if (tick < 0 || tick >= s_ntrace || !s_trace[tick]) return NULL;
    const Json *fs = json_get(s_trace[tick], "fighters");
    for (int i = 0; fs && i < fs->nkids; i++) {
        const Json *f = &fs->kids[i];
        int fsub = (int)json_num(json_get(json_get(json_get(f, "x"), "melee"), "sub"), 0);
        if ((int)json_num(json_get(f, "port"), -1) == port && fsub == sub) return f;
    }
    return NULL;
}

static const Json *traced_fighter(long tick, int port) { return traced_body(tick, port, 0); }
static const Json *traced_entity(long tick, const Entity *e) { return traced_body(tick, e->fighter.port, e->fighter.body); }

static Vec3 jvec3(const Json *a)
{
    return v3((f32)json_num(json_at(a, 0), 0), (f32)json_num(json_at(a, 1), 0), (f32)json_num(json_at(a, 2), 0));
}

// Each tick's held inputs, from the script's events (a function of the tick, for resims).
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

static s32 match_frame(long tick)
{
    if (tick < 0 || tick >= s_ntrace || !s_trace[tick]) return 0;
    return (s32)json_num(json_get(json_get(json_get(s_trace[tick], "x"), "melee"), "match_frame"), 0);
}

// --- oracle source -----------------------------------------------------------------------------

// Gameplay RNG call sites by purpose (the probe logs each draw with its caller). The feed
// remembers how many of a tick's logged draws it has served; that bookkeeping is the harness's,
// outside the World, so a rollback rewinds it (rewind_feed).
static const struct { const char *purpose, *caller; } kRngSites[] = {
    { "rng.wait_anim", "ftCo_8008A7A8" },
    { "rng.damage_fly_roll", "ftCo_8008DCE0" },   // HSD_Randf: served as value * 65536 (its 16 bits)
    { "rng.dead_up", "ftCo_800D3158" },           // HSD_Randi(100): the screen KO's roll
    // Nana's CPU AI (melee_cpu.c)
    { "rng.cpu_init", "ftCo_800A101C" },
    { "rng.cpu_init_x34", "ftCo_800B9704" },
    { "rng.cpu_tick", "ftCo_800B33B0" },
    { "rng.cpu_spacing", "ftCo_800A0CB0" },
    { "rng.cpu_target", "ftCo_800A4BEC" },
    { "rng.cpu_select", "ftCo_800ADE48" },
    { "rng.cpu_down", "ftCo_800AC7D4" },
    { "rng.cpu_ledge", "ftCo_800A0AF4" },
    { "rng.cpu_ledge2", "ftCo_800ACB44" },
    { "rng.cpu_mash", "ftCo_800AC30C" },
    { "rng.cpu_attack", "ftCo_800B4AB0" },
    { "rng.cpu_attack_wait", "ftCo_800B63D8" },
    // Sheik's needles (melee_ft_sheik.c)
    { "rng.needle_y", "shootNeedles" },
    { "rng.needle_y_kb", "fn_80106DB0" },   // Kirby's copy of the needles (ftkirbyspecialseak.c)
    { "rng.needle_land", "itSeakneedlethrown_UnkMotion0_Coll" },
    { "rng.needle_drop_land", "itSeakneedlethrown_UnkMotion1_Coll" },
    { "rng.needle_hit", "it_2725_Logic109_DmgDealt" },
    { "rng.needle_clank", "it_2725_Logic109_Clanked" },
    { "rng.needle_shield", "it_2725_Logic109_HitShield" },
    { "rng.needle_dmg", "it_2725_Logic109_DmgReceived" },
    // held items (melee_helditem.c) and Peach's turnip (melee_ft_peach.c)
    { "rng.held_drop", "Fighter_8006CDA4" },      // a launch knocks the held item loose: HSD_Randi(x418)
    { "rng.veg_rare", "spawnVeg" },               // HSD_Randi(x14) == 0: a rare pull
    { "rng.veg_kind", "pickVeg" },                // which rare item
    { "rng.veg_face", "it_802BD32C" },            // the turnip's face (its damage)
    { "rng.attacks4", "ftPe_AttackS4_Enter" },    // Peach's forward smash weapon: HSD_Randi(3)
    { "rng.spore", "it_802BE2E8" },               // Toad's spore: HSD_Randf for its speed, then its angle
    { "rng.needle_drop", "it_802B00F4" },
    // the Mario family's (melee_ft_mario.c)
    { "rng.misfire", "ftLg_SpecialS_SetVars" },         // Luigi's Green Missile: HSD_Randi(x44) == 0 misfires
    { "rng.vitamin", "ftMr_SpecialN_VitaminRandom" },   // Dr. Mario's Megavitamin colour
    // Kirby (melee_ft_kirby.c, his copy of the Megavitamin in melee_ft_mario.c): the odds of losing the ability to a hit
    { "rng.vitamin_kb", "fn_800F9260" },
    { "rng.kb_stone", "ftKb_SpecialHi_800F346C" },   // the stone's shape
    { "rng.kb_hat_hit", "ftKb_SpecialN_800F5BA4" },
    { "rng.kb_hat_hit_nokb", "ftKb_SpecialN_800F5C34" },
    // Bowser's Fire Breath (melee_ft_koopa.c): the direction pick's HSD_Randi(0x20)s and the flame's two HSD_Randf
    { "rng.link_bomb_dmg", "itLinkBomb_Logic16_DmgReceived" },   // Link's bomb knocked: HSD_Randf
    { "rng.kp_dir", "ftKp_SpecialLw_80134ACC" },
    { "rng.kp_dir_kb", "ftKb_SpecialNKp_800FA588" },   // Kirby's copy of Fire Breath
    { "rng.kp_flame", "itKoopaFlame_Spawn" },
    // the Ice Climbers' Blizzard (melee_ft_popo.c): each piece's HSD_Randf for its angle
    { "rng.blizzard", "itClimbersBlizzard_802C2248" },
    // Mewtwo's Shadow Ball (melee_ft_mewtwo.c): the held ball's two HSD_Randf, the shot's wobble (HSD_Randf, then HSD_Randi(3))
    { "rng.mt_ball", "it_802C5000" },
    { "rng.mt_wobble", "it_802C4D10" },
    // Mr. Game & Watch's Chef (which of the five arcs) and Judgement (the number) (melee_ft_gamewatch.c)
    { "rng.gw_chef", "ftGw_SpecialN_CreateSausage" },
    { "rng.gw_chef_kb", "fn_8010CE5C" },   // Kirby's copy of Chef (ftkirbyspecialgamewatch.c)
    { "rng.gw_judge", "ftGw_SpecialS_GetRandomInt" },
    // Samus's Grapple Beam (melee_ft_samus_grapple.c): the kick each link draws, by the function it is drawn in
    { "rng.gb_ext", "it_802B9328" },
    { "rng.gb_bounce", "it_802B99A0" },
    { "rng.gb_pull", "it_802B900C" },
    { "rng.gb_limp", "it_802B9CE8" },
    { "rng.gb_tether", "it_802B9FD4" },
    // the stages' logic (melee_ground.c)
    { "rng.izumi", "grIzumi_801CC358" },           // Fountain of Dreams' platforms
    { "rng.ps_init", "grStadium_801D13E0" },       // Pokemon Stadium: the first timer
    { "rng.ps", "grStadium_801D4548" },            // Pokemon Stadium: the form and its timer
    { "rng.kongo_go", "fn_801D542C" },             // Kongo Jungle: the spawner's first timer (GO)
    { "rng.kongo", "grKongo_801D7BBC" },           // Kongo Jungle: what comes down the falls, and when
    { "rng.kongo_log", "grKongo_801D6074" },       // Kongo Jungle: a log's place
    { "rng.kongo_float", "grKongo_801D637C" },     // Kongo Jungle: a drifting float's place
    { "rng.corneria_walk", "grCorneria_801E1970" },   // Corneria: the Great Fox's drift
    { "rng.corneria_cannon", "grCorneria_801E1348" }, // Corneria: the laser cannons' volleys (the kind, the count, the wait between)
    { "rng.corneria_arwing", "grCorneria_801DCE1C" }, // Corneria: the Arwings' schedule (the wait to the next, its kind and group)
    { "rng.corneria_arwing_init", "grCorneria_801DE8E4" },
    { "rng.corneria_arwing_ai", "grCorneria_801DED50" },
    { "rng.garden_cranky_init", "grGarden_80203004" },     // Jungle Japes: Cranky's first wait
    { "rng.garden_cranky", "grGarden_80203098" },          // Cranky's waits after a set
    { "rng.garden_klaptrap_init", "grGarden_802031A4" },   // the Klaptrap's first wait
    { "rng.garden_klaptrap", "grGarden_80203250" },        // its lane (the draw at +0xb8) ...
    { "rng.garden_klaptrap_wait", "grGarden_80203250" },   // ... and the wait after a swim (+0x1f4)
    // the random item spawner (melee_itco.c): the first wait (HSD_Randf), the kind (it_8026C65C's HSD_Randi, inlined), the spot,
    // the next wait, a tie of the item's facing, a thrown item's break on landing
    { "rng.item_timer0", "it_8026D018" },
    { "rng.item_kind", "it_8026C75C" },
    { "rng.item_spot", "Stage_80224FDC" },
    { "rng.item_timer", "fn_8026C88C" },
    { "rng.item_dir", "ftLib_GetOpponentsDir" },
    { "rng.item_break", "it_8026DDFC" },
    { "rng.item_nudge", "it_80271D2C" },     // ground items right over one another
    { "rng.item_nudge_ft", "it_80271B60" },  // ... over a fighter's position
    { "rng.item_nudge_heavy", "it_80271F78" },   // ... heavy items over one another
    { "rng.item_open", "it_8027CF30" },      // the capsule's explosion odds
    { "rng.item_drop_vel", "it_8026F53C" },  // a container's item's sideways speed (HSD_Randf)
    { "rng.item_box_open", "it_80286340" },   // a crate: full or empty
    { "rng.item_monster", "it_8026F6BC" },    // a crate's, barrel's or party ball's 1 in 128 monster
    { "rng.item_monster_kind", "it_8026C65C" },
    { "rng.item_box_same", "it_80286248+0x74" },   // a crate's contents: one kind for all, and how many
    { "rng.item_box_count", "it_80286248+0x8c" },
    { "rng.item_taru_tilt", "it_3F14_Logic2_Spawned" },     // a barrel's lean (HSD_Randf, presentation)
    { "rng.item_taru_roll", "it_3F14_Logic2_DmgReceived+0xdc" },   // a light hit rolls it, 1 in x8
    { "rng.item_taru_hurt", "it_3F14_Logic2_DmgReceived+0x88" },   // full or empty, per callback
    { "rng.item_taru_dealt", "it_3F14_Logic2_DmgDealt" },
    { "rng.item_taru_clanked", "it_3F14_Logic2_Clanked" },
    { "rng.item_taru_shield", "it_3F14_Logic2_HitShield" },
    { "rng.item_taru_reflected", "it_3F14_Logic2_Reflected" },
    { "rng.item_kusudama", "it_8028A114" },              // a party ball: rise or blow up
    { "rng.item_kusudama_sfx", "itKusudama_UnkMotion1_Anim" },   // which of its two floating sounds
    { "rng.item_kusudama_drop", "it_80289BE8" },         // its contents: the speeds (HSD_Randf), the pick and the count, in order
    { "rng.item_fflower", "it_802996D0" },
    { "rng.item_sscope_beam", "itSscopebeam_UnkMotion9_Coll" },
    // a shell sent up (shellHit: its speed back, HSD_Randf, and after its first bounce HSD_Randi whether its next landing keeps it)
    { "rng.gshell_shield", "itGShell_Logic14_HitShield" },
    { "rng.gshell_clank", "itGShell_Logic14_Clanked" },
    { "rng.gshell_stomp", "it_8028BC2C" },
    { "rng.rshell_bounce", "it_8028D3B8" },
    { "rng.dosei_voice", "itDosei_Logic7_DmgDealt" },               // a Fire Flower's flame: its speed, its angle (HSD_Randf), its effect (HSD_Randi(4))
};
static long s_rng_tick = -1;
static int s_rng_used[128];   // per site: a tick's draws of that caller served so far

static bool oracle_rng(const char *point, u32 tick, u32 *out)
{
    const char *caller = NULL;
    int site = 0;
    for (int i = 0; i < SM_ARRAY_COUNT(kRngSites); i++)
        if (!strcmp(point, kRngSites[i].purpose)) caller = kRngSites[i].caller, site = i;
    if (!caller || tick >= (u32)s_ntrace || !s_trace[tick]) return false;
    if ((long)tick != s_rng_tick) { s_rng_tick = tick; memset(s_rng_used, 0, sizeof s_rng_used); }
    const Json *rng = json_get(s_trace[tick], "rng");
    int seen = 0;
    for (int i = 0; rng && i < rng->nkids; i++) {
        const Json *c = json_get(&rng->kids[i], "caller");
        if (!c || c->type != JSON_STR || strncmp(c->str, caller, strlen(caller))) continue;
        if (seen++ < s_rng_used[site]) continue;
        s_rng_used[site]++;
        const Json *fn = json_get(&rng->kids[i], "fn");
        f64 v = json_num(json_get(&rng->kids[i], "value"), 0);
        if (fn && fn->type == JSON_STR && !strcmp(fn->str, "HSD_Randf")) *out = (u32)(v * 65536.0);
        else *out = (u32)(s32)v;
        return true;
    }
    return false;
}

// "item.rules": the probe's items-on record (tick 0's x.melee.item_freq and item_mask, "0x" + 16 hex digits); a trace without it has
// no spawner (items off)
static bool oracle_item_rules(MeleeItemRulesFeed *out)
{
    if (s_ntrace < 1 || !s_trace[0]) return false;
    const Json *x = json_get(json_get(s_trace[0], "x"), "melee");
    const Json *fq = json_get(x, "item_freq"), *mk = json_get(x, "item_mask");
    out->freq = -1;
    out->mask_lo = out->mask_hi = 0;
    if (fq && mk && mk->type == JSON_STR) {
        unsigned long long m = strtoull(mk->str, NULL, 16);
        out->freq = (s32)json_num(fq, -1);
        out->mask_lo = (u32)m, out->mask_hi = (u32)(m >> 32);
    }
    return true;
}

// "stage.ps_load": how many frames Pokemon Stadium's form file took to load (its controller's
// state 1, which waits for the disc): the traced run of state 1 that the sim is in at `tick`.
static int ps_state(long t)
{
    if (t < 0 || t >= s_ntrace || !s_trace[t]) return -1;
    const Json *ps = json_get(json_get(json_get(json_get(s_trace[t], "x"), "melee"), "stage"), "ps");
    return ps ? (int)json_num(json_get(ps, "state"), -1) : -1;
}

static bool oracle_ps_load(u32 tick, s32 *out)
{
    long t = (long)tick;
    if (ps_state(t) != 1) t--;   // the frame the load finishes already shows state 2
    while (t >= 0 && t < s_ntrace && s_trace[t]) {
        const Json *ps = json_get(json_get(json_get(json_get(s_trace[t], "x"), "melee"), "stage"), "ps");
        if (!ps || (int)json_num(json_get(ps, "state"), -1) != 1) break;
        t--;
    }
    long start = t + 1, end = start;   // first tick showing state 1
    while (end < s_ntrace && s_trace[end]) {
        const Json *ps = json_get(json_get(json_get(json_get(s_trace[end], "x"), "melee"), "stage"), "ps");
        if (!ps || (int)json_num(json_get(ps, "state"), -1) != 1) break;
        end++;
    }
    if (end == start) return false;
    *out = (s32)(end - start);
    return true;
}

// The tick the fighters' input came on (GO: ftLib_EnableAllInput, which also starts the stage's
// GO-started logic), from the probe's x.melee.input_disabled; -1 when the trace doesn't have it.
static long s_go_tick = -1;
static void find_go(void)
{
    for (long t = 0; t < s_ntrace; t++) {
        const Json *fs = s_trace[t] ? json_get(s_trace[t], "fighters") : NULL;
        const Json *d = fs && fs->nkids ? json_get(json_get(json_get(&fs->kids[0], "x"), "melee"), "input_disabled") : NULL;
        if (!d) return;
        if (json_num(d, 1) == 0) {
            s_go_tick = t;
            return;
        }
    }
}

// "hit.contacts": the tick's traced hit, shield and clank events on one victim.
static bool oracle_contacts(World *w, s32 entity, u32 tick, MeleeContactFeed *o)
{
    if (tick >= (u32)s_ntrace || !s_trace[tick]) return false;
    memset(o, 0, sizeof *o);
    int vport = w->entities[entity].fighter.port, vsub = w->entities[entity].fighter.body;
    const Json *evs = json_get(s_trace[tick], "events");
    for (int i = 0; evs && i < evs->nkids && o->n < MELEE_FEED_CONTACTS; i++) {
        const Json *e = &evs->kids[i];
        const Json *ty = json_get(e, "type");
        if (!ty || ty->type != JSON_STR || (int)json_num(json_get(e, "victim"), -1) != vport ||
            (int)json_num(json_get(e, "victim_sub"), 0) != vsub)
            continue;
        u8 kind;
        if (!strcmp(ty->str, "hit")) kind = SM_HEV_HIT;
        else if (!strcmp(ty->str, "shield")) kind = SM_HEV_SHIELD;
        else if (!strcmp(ty->str, "clank")) kind = SM_HEV_CLANK;
        else if (!strcmp(ty->str, "reflect")) kind = SM_HEV_REFLECT;
        else if (!strcmp(ty->str, "absorb")) kind = SM_HEV_ABSORB;
        else if (!strcmp(ty->str, "detect")) kind = MELEE_HEV_DETECT;   // an inert hitbox's touch
        else continue;
        s32 ai = -1, iid = -1;
        const Json *item = json_get(e, "attacker_item");
        if (item) {
            // an item's contact: the item with that id (Item.x1C); the stepping World finds it
            // (melee_hit.c), which may be a snapshot's copy of this one
            iid = (s32)json_num(item, -1);
            ai = 0;
        } else {
            int aport = (int)json_num(json_get(e, "attacker"), -1), asub = (int)json_num(json_get(e, "attacker_sub"), 0);
            for (s32 k = 0; k < w->nentities; k++)
                if (w->entities[k].kind == SM_KIND_FIGHTER && w->entities[k].fighter.port == aport &&
                    w->entities[k].fighter.body == asub)
                    ai = k;
        }
        if (ai < 0) continue;
        o->c[o->n].kind = kind;
        o->c[o->n].attacker = (s8)ai;
        o->item[o->n] = iid;
        o->c[o->n].hitbox = (s8)json_num(json_get(e, "hitbox"), 0);
        o->c[o->n].other = (s8)json_num(json_get(e, kind == SM_HEV_CLANK ? "victim_hitbox" : "hurtbox"), -1);
        f32 ov = (f32)json_num(json_get(json_get(json_get(e, "x"), "melee"), "coll_distance"), 100.0);
        memcpy(&o->ov[o->n], &ov, 4);
        o->n++;
    }
    return true;
}

// "partner.cpu": a partner's CPU pad while its AI drives it (melee_players.c), from its traced input:
// the processed stick and C-stick (the pad's s8 / 127 or / 128), its buttons and trigger.
static s8 axis_s8(f64 v) { return (s8)(v >= 0 ? (s32)(v * 127.0 + 0.5) : (s32)(v * 128.0 - 0.5)); }
static bool oracle_partner(World *w, s32 entity, u32 tick, MeleeFollow *o)
{
    const Json *f = traced_entity((long)tick, &w->entities[entity]);
    if (!f) return false;
    const Json *st = json_get(f, "stick"), *xm = json_get(json_get(f, "x"), "melee");
    const Json *cs = json_get(xm, "cstick");
    memset(o, 0, sizeof *o);
    o->lx = axis_s8(json_num(json_at(st, 0), 0)), o->ly = axis_s8(json_num(json_at(st, 1), 0));
    o->cx = axis_s8(json_num(json_at(cs, 0), 0)), o->cy = axis_s8(json_num(json_at(cs, 1), 0));
    f64 tr = json_num(json_get(xm, "trigger"), 0);
    o->lt = o->rt = (u8)(s32)(tr * 255.0 + 0.5);
    o->buttons = (u32)json_num(json_get(f, "buttons"), 0);
    return true;
}

static bool oracle_get(OracleSource *src, s32 entity, const char *point, u32 tick, void *out, size_t size)
{
    World *w = src->user;
    if (entity >= 0 && !strcmp(point, "partner.cpu") && size == sizeof(MeleeFollow)) return oracle_partner(w, entity, tick, out);
    if (entity >= 0 && s_feed_hits && !strcmp(point, "hit.contacts") && size == sizeof(MeleeContactFeed))
        return oracle_contacts(w, entity, tick, out);
    if (!strncmp(point, "rng.", 4) && size == sizeof(u32)) return oracle_rng(point, tick, out);
    if (!strcmp(point, "stage.ps_load") && size == sizeof(s32)) return oracle_ps_load(tick, out);
    if (!strcmp(point, "item.rules") && size == sizeof(MeleeItemRulesFeed)) return oracle_item_rules(out);
    if (entity < 0 || strcmp(point, "collide") || !s_feed_collide || size != sizeof(MeleeCollOracle)) return false;
    int port = w->entities[entity].fighter.port, sub = w->entities[entity].fighter.body;
    // The trace holds the end of the tick; a launch later in the tick (Resolve, after Collide)
    // changes the ground state it shows, so a tick with a damage event on this fighter isn't fed.
    const Json *evs = json_get(s_trace[tick], "events");
    for (int i = 0; evs && i < evs->nkids; i++) {
        const Json *ty = json_get(&evs->kids[i], "type");
        if (ty && ty->type == JSON_STR && !strcmp(ty->str, "damage") && (int)json_num(json_get(&evs->kids[i], "victim"), -1) == port &&
            (int)json_num(json_get(&evs->kids[i], "victim_sub"), 0) == sub)
            return false;
    }
    const Json *now = traced_body((long)tick, port, sub);
    if (!now) return false;
    MeleeCollOracle *o = out;
    o->pos = jvec3(json_get(now, "pos"));
    o->ground = json_bool(json_get(now, "ground"), false);
    const Json *xm = json_get(json_get(now, "x"), "melee");
    o->floor_line = (s32)json_num(json_get(xm, "floor_line"), -1);
    o->env_flags = (u32)json_num(json_get(xm, "env_flags"), 0);
    return true;
}

// --- --sfx-out ----------------------------------------------------------------------------------------

#define MAX_SFX 32768
typedef struct SfxRec { long tick; s32 port; SimEvent ev; AuCauseRaw why; } SfxRec;
static SfxRec s_sfx[MAX_SFX];
static int s_nsfx;
static Sim *s_sfx_sim;

static s32 entity_port(const World *w, s32 i)
{
    if (i < 0 || i >= w->nentities) return -1;
    const Entity *e = &w->entities[i];
    if (e->kind == SM_KIND_FIGHTER) return e->fighter.port;
    if (e->kind == SM_KIND_ARTICLE) {   // an item speaks for its owner
        s32 o = (s32)(e->link.owner & 0xFF);
        if (o >= 0 && o < w->nentities && w->entities[o].kind == SM_KIND_FIGHTER) return w->entities[o].fighter.port;
    }
    return -1;
}

// --fx-sink: every cosmetic event counted (the effects' emission running, its outputs unused), to show
// the traces don't change with a sink attached (the app always has one).
static u64 s_nevents;
static void count_emit(void *user, const SimEvent *ev)
{
    (void)user, (void)ev;
    s_nevents++;
}

// --fx-out FILE: every MELEE_EV_GFX as a row (tick, entity, gfx id, spawn kind, flags, joint, vector), then the event goes on to the
// sfx/count sink. For comparing effect requests with the game's (tools/melee_fxdiff.py).
static FILE *s_fx_out;
static void (*s_fx_next)(void *, const SimEvent *);
static void fx_emit(void *user, const SimEvent *ev)
{
    if (ev->kind == MELEE_EV_GFX && ev->nargs >= 5) {
        const u32 *a = ev->args;
        float v[3];
        memcpy(v, a + 2, sizeof v);
        fprintf(s_fx_out, "{\"tick\":%u,\"entity\":%d,\"gfx\":%u,\"spawn\":%u,\"flags\":%u,\"joint\":%d,\"pos\":[%.4f,%.4f,%.4f]}\n",
                ev->tick, ev->entity, a[0] & 0xFFFFu, a[0] >> 16 & 0xFFu, a[0] >> 24,
                (a[1] & 0xFFFFu) == 0xFFFFu ? -1 : (s32)(a[1] & 0xFFFFu), v[0], v[1], v[2]);
    }
    s_fx_next(user, ev);
}

static void sfx_emit(void *user, const SimEvent *ev)
{
    s_nevents++;
    (void)user;
    if (ev->kind < MELEE_EV_SFX || ev->kind > MELEE_EV_BGM) return;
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
    MeleeAudioSetup st = { s_stage, { -1, -1, -1, -1, -1, -1, -1, -1 }, 0 };
    for (int p = 0; p < 4; p++)
        if (s_kind[p] >= 0) st.fighter_kinds[st.nfighters++] = s_kind[p];
    static AuMixer mix;
    au_mix_init(&mix);
    MeleeAudio *ma = melee_audio_create(&mix, &st);
    if (!ma) die("no Melee sound data");
    AuGame g = melee_audio_game(ma);
    qsort(s_sfx, (size_t)s_nsfx, sizeof *s_sfx, cmp_sfx);
    const u32 per = AU_RATE / 60;
    u32 total = (u32)(ticks + 1) * per;
    f32 *out = calloc((size_t)total * 2, sizeof(f32));
    int k = 0;
    for (long t = -1; t < ticks; t++) {
        for (; k < s_nsfx && s_sfx[k].tick <= t; k++) {
            if (!g.want(g.self, &s_sfx[k].ev)) continue;
            FxInst fi;
            memset(&fi, 0, sizeof fi);
            fi.alive = fi.confirmed = fi.final = 1;
            fi.tick = (u64)(s_sfx[k].tick + 1);
            fi.ev = s_sfx[k].ev;
            s_label_cur = &s_sfx[k];
            g.spawn(g.self, &fi);
            g.final(g.self, &fi);
        }
        au_mix_render(&mix, out + 2 * (size_t)(t + 1) * per, per);
    }
    if (!au_wav_write_f32(path, out, total, 2, AU_RATE)) die("cannot write --wav-out");
    free(out);
    melee_audio_destroy(ma);
}

static void write_sfx(const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) die("cannot open --sfx-out");
    MeleeAudioSetup st = { s_stage, { -1, -1, -1, -1, -1, -1, -1, -1 }, 0 };
    for (int p = 0; p < 4; p++)
        if (s_kind[p] >= 0) st.fighter_kinds[st.nfighters++] = s_kind[p];
    static AuMixer mix;
    au_mix_init(&mix);
    MeleeAudio *ma = melee_audio_create(&mix, &st);
    qsort(s_sfx, (size_t)s_nsfx, sizeof *s_sfx, cmp_sfx);
    for (int i = 0; i < s_nsfx; i++) {
        const SfxRec *r = &s_sfx[i];
        const u32 *a = r->ev.args;
        if (r->ev.kind == MELEE_EV_SFX) {
            s32 ids[4], n = 1;
            ids[0] = (s32)a[MSFX_ID];
            if (a[MSFX_FLAGS] & MSFX_F_STEP) n = melee_audio_step_ids(ma, a, ids, 4);
            for (s32 k = 0; k < n; k++)
                fprintf(f, "{\"tick\":%ld,\"type\":\"play\",\"id\":%d,\"port\":%d,\"entity\":%d,\"vol\":%u,\"pan\":%u,"
                           "\"track\":%u,\"pitch\":%d,\"flags\":%u}\n",
                        r->tick, ids[k], r->port, r->ev.entity, a[MSFX_VOL], a[MSFX_PAN], a[MSFX_TRACK], (s32)a[MSFX_PITCH],
                        a[MSFX_FLAGS]);
        } else if (r->ev.kind == MELEE_EV_SFX_STOP) {
            fprintf(f, "{\"tick\":%ld,\"type\":\"stop\",\"port\":%d,\"entity\":%d,\"mask\":%u,\"flags\":%u}\n", r->tick,
                    r->port, r->ev.entity, a[0], a[1]);
        } else {
            s32 song = melee_audio_bgm_for_roll(ma, a[0]);
            const char *nm = melee_audio_bgm_name(song);
            fprintf(f, "{\"tick\":%ld,\"type\":\"bgm\",\"roll\":%u,\"song\":\"%s\"}\n", r->tick, a[0], nm ? nm : "");
        }
    }
    melee_audio_destroy(ma);
    fclose(f);
}

// --- harness hooks --------------------------------------------------------------------------------

static void prepare(Sim *s, long t, void *user)
{
    (void)user;
    World *w = &s->world;
    // Match flow from the real game: control is on once its match clock runs.
    bool enabled = match_frame(t) > 0;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER && e->kind != SM_KIND_DORMANT) continue;
        e->input.raw = s_held[t][e->fighter.port];
        melee_ext(e)->in.disabled = !enabled;
        // the script's percent directives, at the start of their tick, before its inputs
        for (int k = 0; k < s_npct; k++)
            if (s_pct[k].tick == t && s_pct[k].port == e->fighter.port) e->fighter.percent = s_pct[k].value;
    }
    w->tick = (u32)t;
    if (t == s_go_tick) melee_ground_hold(w, false);
}

// The RNG feed's per-tick bookkeeping goes back to the start of tick t.
static void rewind_feed(Sim *s, long t, void *user)
{
    (void)s, (void)t, (void)user;
    s_rng_tick = -1;
    memset(s_rng_used, 0, sizeof s_rng_used);
}

static const MeleesimEmbed *s_embed;   // meleesim_embed.h: NULL in meleesim itself

static void write_tick(const Sim *s, long t, FILE *out, void *user)
{
    (void)user;
    if (s_embed && s_embed->after_tick) s_embed->after_tick(s, t, s_embed->user);
    const World *w = &s->world;
    s32 gs = s_trace[t] ? (s32)json_num(json_get(s_trace[t], "game_status"), 0) : 0;
    fprintf(out, "{\"tick\":%ld,\"game\":\"melee\",\"game_status\":%d,\"x\":{\"melee\":{\"match_frame\":%d",
            t, gs, match_frame(t));
    melee_ground_trace(w, out);
    fputs("}}", out);
    if (s_hits) melee_trace_events(w, out);
    fputs(",\"fighters\":[", out);
    bool first = true;
    for (s32 i = 0; i < w->nentities; i++) {
        if (w->entities[i].kind != SM_KIND_FIGHTER) continue;
        if (!first) fputc(',', out);
        first = false;
        melee_trace_fighter(w, &w->entities[i], out, s_hits);
    }
    fputc(']', out);
    melee_trace_items(w, out);
    fputs("}\n", out);
#ifdef MELEESIM_TICK_HOOK
    // A tool built around this harness (engine/frontend/tools/meleegfx.c) sees each tick's World.
    MELEESIM_TICK_HOOK(s, t);
#endif
}

#ifndef MELEESIM_EMBED
int main(int argc, char **argv) { return meleesim_main(argc, argv, NULL); }
#endif

int meleesim_main(int argc, char **argv, const MeleesimEmbed *embed)
{
    s_embed = embed;
    const char *iso = NULL, *inputs = NULL, *trace = NULL, *outp = NULL, *sfx_out = NULL, *wav_out = NULL;
    long ticks = 0;
    bool fx_sink = false;
    const char *fx_out = NULL;
    HarnessOpts ho = { 0 };
    for (int i = 1; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;   // --cache-dir DIR, --no-cache (sm_cache.h)
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--inputs") && i + 1 < argc) inputs = argv[++i];
        else if (!strcmp(argv[i], "--trace") && i + 1 < argc) trace = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) outp = argv[++i];
        else if (!strcmp(argv[i], "--ticks") && i + 1 < argc) ticks = atol(argv[++i]);
        else if (!strcmp(argv[i], "--feed") && i + 1 < argc) {
            ++i;
            if (!strcmp(argv[i], "collide")) s_feed_collide = true;
            else if (!strcmp(argv[i], "hits")) s_feed_hits = true;
            else die("--feed takes collide or hits");
        }
        else if (!strcmp(argv[i], "--partner") && i + 1 < argc) s_partner = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--sfx-out") && i + 1 < argc) sfx_out = argv[++i];
        else if (!strcmp(argv[i], "--wav-out") && i + 1 < argc) wav_out = argv[++i];
        else if (!strcmp(argv[i], "--fx-sink")) fx_sink = true;
        else if (!strcmp(argv[i], "--fx-out") && i + 1 < argc) fx_out = argv[++i];
        else if (harness_arg(&ho, argc, argv, &i)) continue;
        else die("usage: meleesim --iso ISO --inputs SCRIPT --trace EXPECTED [--feed collide|hits] [--out OUT] [--ticks N] "
                 "[--partner PORTMASK] [--fx-sink] " HARNESS_USAGE);
    }
    if (!iso || !inputs || !trace) die("--iso, --inputs and --trace are required");
    char err[256];
    if (melee_open(iso, err, sizeof err)) die(err);
    load_script(inputs);
    load_trace(trace);
    if (!s_ntrace) die("empty trace");
    if (!ticks || ticks > s_ntrace) ticks = s_ntrace;
    build_inputs(ticks);

    // Match setup: every asset is loaded here, before tick 0.
    MatchAssets *assets = malloc(sizeof *assets);
    match_assets_init(assets);
    if (melee_match_begin(assets, err, sizeof err)) die(err);
    s32 chr[4] = { -1, -1, -1, -1 };
    for (int port = 0; port < 4; port++) {
        if (s_kind[port] < 0) continue;
        for (int q = 0; q < port; q++)
            if (s_kind[q] == s_kind[port]) chr[port] = chr[q];
        if (chr[port] < 0) chr[port] = melee_match_add_char(assets, s_kind[port]);
        if (chr[port] < 0) die("fighter not supported yet");
        SmBodySpec b[SM_PLAYER_BODIES];
        u32 nb = melee_bodies(s_kind[port], b, SM_PLAYER_BODIES - 1);
        for (u32 k = 0; k < nb; k++)
            if (sim_char_for(assets, SM_GAME_MELEE, b[k].kind) < 0 && melee_match_add_char(assets, b[k].kind) < 0)
                die("a fighter's other half isn't supported");
    }
    if (melee_match_set_stage(assets, s_stage, err, sizeof err)) die(err);
    melee_match_end(assets);

    s32 nfighters = 0;
    for (int port = 0; port < 4; port++) {
        SmBodySpec b[SM_PLAYER_BODIES];
        if (s_kind[port] >= 0) nfighters += 1 + (s32)melee_bodies(s_kind[port], b, SM_PLAYER_BODIES - 1) + (s32)(s_partner >> port & 1);
    }
    static Sim sim;
    // the fighters' slots, then the items' (melee_item.h)
    s32 cap = nfighters + MELEE_ITEM_SLOTS;
    sim_init(&sim, assets, 0, cap < SM_MAX_ENTITIES ? cap : SM_MAX_ENTITIES);
    World *w = &sim.world;
    OracleSource src = { oracle_get, w };
    sim.oracle = &src;
    // The stage's GO-started logic waits for the traced GO (the probe's countdown; normal play has none)
    find_go();
    if (s_go_tick > 0) melee_ground_hold(w, true);
    if (sfx_out || wav_out) {
        s_sfx_sim = &sim;
        sim.events = (SimEventSink){ sfx_emit, NULL };
    } else if (fx_sink || fx_out) {
        sim.events = (SimEventSink){ count_emit, NULL };
    }
    if (fx_out) {
        s_fx_out = fopen(fx_out, "w");
        if (!s_fx_out) die("cannot open --fx-out");
        s_fx_next = sim.events.emit;
        sim.events = (SimEventSink){ fx_emit, NULL };
    }

    for (int port = 0; port < 4; port++) {
        if (s_kind[port] < 0) continue;
        const Json *f0 = traced_fighter(0, port);
        if (!f0) die("trace has no first record for a scripted fighter");
        Vec3 pos = jvec3(json_get(f0, "pos"));
        Vec3 vel = jvec3(json_get(json_get(f0, "vel"), "self"));
        pos = v3_sub(pos, vel);
        s32 facing = json_num(json_get(f0, "facing"), 1) < 0 ? -1 : 1;
        w->tick = (u32)-1;
        Entity *e = melee_spawn_fighter(w, (CharId)chr[port], port, pos, facing);
        if (!e) die("fighter not supported yet");
        if (json_get(f0, "hurtboxes")) s_hits = true;
        melee_ext(e)->in.disabled = 1;
        player_add_body(w, e, SM_BODY_LEADER);
        // The player's other fighters (ARCHITECTURE §2.9): each where the trace has it at tick 0 (a
        // sleeping one isn't traced: where the first stands), created right after the first as the game does.
        SmBodySpec b[SM_PLAYER_BODIES];
        u32 nb = melee_bodies(s_kind[port], b, SM_PLAYER_BODIES - 1);
        for (u32 k = 0; k < nb; k++) {
            s32 bc = sim_char_for(assets, SM_GAME_MELEE, b[k].kind);
            if (bc < 0) die("a fighter's other half isn't loaded");
            const Json *fb = traced_body(0, port, (int)k + 1);
            Vec3 bp = fb ? v3_sub(jvec3(json_get(fb, "pos")), jvec3(json_get(json_get(fb, "vel"), "self"))) : pos;
            Entity *be = melee_spawn_fighter(w, (CharId)bc, port, bp, facing);
            if (!be) die("fighter not supported yet");
            melee_ext(be)->in.disabled = 1;
            player_add_body(w, be, (SmBodyRole)b[k].role);
            if (b[k].role == SM_BODY_FORM) be->kind = SM_KIND_DORMANT;
        }
        if ((s_partner >> port & 1) && !player_partner(w, port)) {   // (the Ice Climbers have Nana)
            Entity *pe = sim_add_partner(&sim, port);
            if (!pe) die("--partner: no room for a partner");
            melee_ext(pe)->in.disabled = 1;
        }
    }

    // Without `skip_entry` the probe's match plays the entrance (Player flag bit 3): every fighter body enters it where it
    // spawned, as the frontend's countdown has it (sim_countdown_enable -> GameModule.entry), without the countdown itself
    // (control comes with the traced GO)
    if (s_entry)
        for (s32 i = 0; i < w->nentities; i++)
            if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].game == SM_GAME_MELEE) melee_entry_begin(w, &w->entities[i]);
    if (s_embed && s_embed->setup) s_embed->setup(&sim, s_stage, s_kind, s_embed->user);
    FILE *out = outp ? fopen(outp, "w") : stdout;
    if (!out) die("cannot open output");
    HarnessHooks hooks = { prepare, rewind_feed, write_tick, NULL };
    int rc = harness_run(&sim, &hooks, &ho, ticks, out);
    if (wav_out) write_wav(wav_out, ticks);
    if (sfx_out) write_sfx(sfx_out);
    if (s_fx_out) fclose(s_fx_out);
    if (fx_sink) fprintf(stderr, "meleesim: %llu cosmetic events\n", (unsigned long long)s_nevents);
    if (ho.measure) fprintf(stderr, "measure: MatchAssets hash %016llx\n", (unsigned long long)match_assets_hash(assets));
    if (out != stdout) fclose(out);
    return rc;
}
