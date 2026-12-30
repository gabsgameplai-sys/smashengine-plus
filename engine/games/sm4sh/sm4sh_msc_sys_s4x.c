// sm4sh_msc_sys_s4x.c — natives and rules of the specials PB-S4-SPECIALS turned on: Robin's four (Thunder, Arcfire, Elwind, Nosferatu, his
// tomes' uses and the Levin Sword), Palutena's Warp, Bowser Jr.'s Abandon Ship, Villager's Balloon Trip and Wii Fit Trainer's Deep Breathing,
// bound from the Cemu systrace of the recordings tests/sm4sh/sp_reflet_*, sp_palutena_hi_*, sp_koopajr_hi_*, sp_wiifit_lw_*, sp_murabito_hi_*.
// What the game keeps in its own code (instance work set at spawn, kinetic types, status changes a game-script flag sets off) is here; the MSC
// runs the rest. Only the fighters named here see these rules. Each binding names the recording that showed it; the facts are in
// research/sm4sh/claims.toml (sm4sh.reflet.*, sm4sh.palutena.warp, sm4sh.koopajr.abandon-kinetics, sm4sh.murabito.balloon-trip,
// sm4sh.wiifit.deep-breathing) and docs/porting/sm4sh.md ("Reference by area", ported articles by fighter).
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_msc.h"
#include "sm4sh_msc_fx.h"
#include "sm4sh_sound.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"

#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))

static f32 asf_x(u32 u)
{
    f32 f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static u32 asu_x(f32 f)
{
    u32 u;
    memcpy(&u, &f, sizeof u);
    return u;
}

// The fighters this file serves.
// (PB-S4-SPECIALS2: the veterans' specials the approximate mask left off until then, from X_LINK on)
enum { X_NONE, X_ROBIN, X_PALUTENA, X_KOOPAJR, X_ROSETTA, X_WIIFIT, X_MURABITO, X_GAMEWATCH,
       X_LINK, X_SAMUS, X_KIRBY, X_LUIGI, X_NESS, X_KOOPA, X_WARIO, X_IKE, X_LIZARDON, X_LUCAS, X_KAMUI };

static int who(const World *w, const Entity *e)
{
    if (!w || !e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return X_NONE;
    static const char *const kNames[] = { NULL, "reflet", "palutena", "koopajr", "rosetta", "wiifit", "murabito", "gamewatch",
                                          "link", "samus", "kirby", "luigi", "ness", "koopa", "wario", "ike", "lizardon", "lucas", "kamui" };
    const char *n = sm4sh_char(w, e)->base.name;
    if (!strcmp(n, "toonlink")) return X_LINK;   // (his MSC is Link's, his articles Link's: S4P-G1)
    for (int i = 1; i < (int)SM_ARRAY_COUNT(kNames); i++)
        if (!strcmp(n, kNames[i])) return i;
    return X_NONE;
}

bool sm4sh_msc_s4x_robin(const World *w, const Entity *e) { return who(w, e) == X_ROBIN; }

// Kirby in a copy status: the copied fighter, whose natives here his copy's MSC calls the same way (sm4sh_weapon.c sm4sh_kirby_copy_chr; claim
// sm4sh.kirby.copy-articles); else who he is
static int who_copy(const World *w, const Entity *e)
{
    const int f = who(w, e);
    const s32 c = f == X_KIRBY ? sm4sh_kirby_copy_chr(w, e) : -1;
    if (c < 0) return f;
    static const char *const kCopied[] = { [X_LINK] = "link", [X_NESS] = "ness", [X_LUCAS] = "lucas", [X_KOOPA] = "koopa" };
    for (int i = 0; i < (int)SM_ARRAY_COUNT(kCopied); i++)
        if (kCopied[i] && !strcmp(world_char(w, (CharId)c)->name, kCopied[i])) return i;
    return f;
}

static s32 rel(const World *w, const Entity *e);

// Charizard's Flamethrower loop (0x152, int 4 == 1) lasts while B is held (sp_lizardon_n_hold; claim sm4sh.lizardon.flame-count)
bool sm4sh_msc_s4x_long_hold(World *w, Entity *e)
{
    return who(w, e) == X_LIZARDON && sm4sh_cext(e)->status == sm4sh_char(w, e)->msc_first && sm4sh_work_int(w, e, 0x11000004u) == 1;
}

// Statuses whose MSC main alone ends them, however long their motion has stood at its end: the approximate watchdog leaves them be. Mr. Game &
// Watch's Parachute (0x157: SpecialHiOpen's 121 frames are over long before a high fall's floor; its main goes to 0x158 on the ground or a flick
// down, script_2283) and his bucket (0x159: its main ends it on the ground only once B is let go, flag 0x2100000E with the motion's end,
// script_2299; held, it stays out for good). Ours cut both 6 frames after their motions ended (the 2026-12-28 playtest, mrgamewatch notes 1
// and 6: "he detaches from his parachute after a while", "holding B should keep the bucket out forever"; claim sm4sh.gamewatch.own-end)
bool sm4sh_msc_s4x_own_end(const World *w, const Entity *e)
{
    const s32 r = who(w, e) == X_GAMEWATCH ? rel(w, e) : -1;
    return r == 5 || r == 7;
}
bool sm4sh_msc_s4x_vet(const World *w, const Entity *e) { return who(w, e) >= X_LINK; }

static s32 rel(const World *w, const Entity *e) { return sm4sh_cext(e)->status - sm4sh_char(w, e)->msc_first; }

// The fighters whose specials' natives are bound here: their statuses end by their own counters, so the approximate watchdog only cuts one
// that runs 300 frames (sm4sh_msc_approx_watchdog).
// (and Kirby's Stone, 0x175, whose motion has no animation: it holds for its row's 150 frames on the floor, sp_kirby_lw_air 424 .. 572)
bool sm4sh_msc_s4x_bound(const World *w, const Entity *e)
{
    int f = who(w, e);
    return f == X_ROBIN || f == X_PALUTENA || (f == X_KIRBY && rel(w, e) == 0x23);
}

// Palutena's Warp (0x15C) is intangible throughout (sp_palutena_hi_side 395 .. 410, the probe's body status 2; claim sm4sh.palutena.warp).
bool sm4sh_msc_s4x_intangible(const World *w, const Entity *e) { return who(w, e) == X_PALUTENA && rel(w, e) == 10; }

// Robin's tomes: the instance ints his scripts read as each tome's (and the Levin Sword's) uses left. The game's own code sets them when he
// is made; the first reads of the recordings give them (claim sm4sh.reflet.tome-uses): Thunder's 20 points (int 0x83; a level costs 1 / 3
// / 5 / 8 of them, its vl row's columns 4 .. 7), Nosferatu's 4 (0x86), Elwind's 18 (0x8A), the Levin Sword's 8 (0x8C); Arcfire's 6 are instance float 0x2F.
static const struct { u32 id; s32 v; } kRobinUses[] = {
    { 0x10000083u, 20 }, { 0x10000086u, 4 }, { 0x1000008Au, 18 }, { 0x1000008Cu, 8 },
};

enum { RB_THUNDER, RB_ARCFIRE, RB_ELWIND, RB_NOSFERATU, RB_SWORD, RB_N };
static const struct { u8 kind; u32 uses, timer; u8 max, again; } kBooks[RB_N] = {
    [RB_THUNDER] = { 0, 0x10000083u, 0x10000084u, 5, 9 },    // (20 points, 720 frames)
    [RB_ARCFIRE] = { 4, 0, 0x1000008Fu, 6, 10 },              // (6 uses in instance float 0x2F, 720)
    [RB_ELWIND] = { 5, 0x1000008Au, 0x1000008Bu, 7, 11 },     // (18, 480)
    [RB_NOSFERATU] = { 6, 0x10000086u, 0x10000087u, 8, 12 },  // (4, 2400)
    [RB_SWORD] = { 7, 0x1000008Cu, 0x1000008Eu, 0, 2 },       // (8, 600)
};
static const u32 kRevive = 0x10000093u;
static f32 robin_p14(World *w, Entity *e, u32 n) { return sm4sh_vl(w, e, sm4sh_char(w, e), 15, 48 + n); }
static f32 *arcfire_uses(Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    for (u32 i = 0; i < 8; i++)
        if (x->mw.ifloat_id[i] == 0x2Fu + 1u) return &x->mw.ifloat[i];
    return NULL;
}

// Bowser's Fire Breath strength (the game's code: instance floats 0x2F and 0x30, which his breath reads each tick and gives each flame, its speed and
// its scale's cap; claim sm4sh.koopa.breath-fuel). Each starts at his SpecialN row's column 6 / 10 (1.2 / 1.7) and loses (start - column 7 / 11)
// over column 8 / 12 ticks (0.0035 / 0.005 a tick, down to 0.15 / 0.2) on each tick his breath's main reads it (sp_koopa_n_breath 422 .. 470: 1.1965,
// 1.193 .. 1.0285; 1.695, 1.69 ..); out of the breath it comes back over column 9 / 13 ticks (700, not recorded).
static const struct { u32 id; u32 full, low, drain, back; } kFuel[2] = { { 0x2Fu, 6, 7, 8, 9 }, { 0x30u, 10, 11, 12, 13 } };
#define KOOPA_BREATH 0x152
static f32 koopa_n(World *w, Entity *e, u32 k)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    u32 g = 12;
    if (who(w, e) == X_KIRBY) {   // (his copy: Bowser's row, sm4sh_match.c copy_params)
        const s32 kind = sm4sh_work_int(w, e, 0x100000A4u);
        g = kind > 0 && kind < SM4SH_COPY_KINDS ? ch->copy_vl[kind] : 0;
        if (!g) return 0.0F;
    }
    return sm4sh_vl(w, e, ch, g, k);
}
static f32 *koopa_fuel(Entity *e, u32 id)
{
    Sm4shExt *x = sm4sh_ext(e);
    for (u32 i = 0; i < 8; i++)
        if (x->mw.ifloat_id[i] == id + 1u) return &x->mw.ifloat[i];
    return NULL;
}
// Kirby's copied Fire Breath reads the same floats 0x2F / 0x30 (sp_kirby_copy_koopa_b3 552 `17: 0 2f -> 1.1965`, Bowser's first read): they start
// full in a free instance float of his at the copy's first read (his own specials keep none there; what refills them out of the breath is not recorded)
static f32 *kirby_fuel(World *w, Entity *e, u32 i)
{
    f32 *v = koopa_fuel(e, kFuel[i].id);
    if (v) return v;
    Sm4shExt *x = sm4sh_ext(e);
    for (u32 k = 8; k-- > 0;)
        if (x->mw.ifloat_id[k] == 0) {
            x->mw.ifloat_id[k] = kFuel[i].id + 1u;
            x->mw.ifloat[k] = koopa_n(w, e, kFuel[i].full);
            return &x->mw.ifloat[k];
        }
    return NULL;
}
static void koopa_fuel_step(World *w, Entity *e, u32 i, bool drain)
{
    f32 *v = koopa_fuel(e, kFuel[i].id);
    if (!v) return;
    f32 full = koopa_n(w, e, kFuel[i].full), low = koopa_n(w, e, kFuel[i].low), t = koopa_n(w, e, drain ? kFuel[i].drain : kFuel[i].back);
    if (t <= 0.0F) return;
    f32 step = (full - low) / t;
    *v = drain ? (*v - step < low ? low : *v - step) : (*v + step > full ? full : *v + step);
}

// Charizard's Flamethrower fuel (the game's code: instance floats 0x30 and 0x31, the flames' floats 1 and 2; claim sm4sh.lizardon.flame): from his
// SpecialN row's columns 6 / 10 (1.0) they lose (column 6 - column 7) / column 8 and (column 10 - column 11) / column 12 (0.00283 / 0.00263) a
// tick from the loop's second tick, down to columns 7 / 11 (0.15 / 0.21) (sp_lizardon_n_flame 468: 0.99716 / 0.99736, the first flame's floats);
// out of the breath they come back over columns 9 / 13 ticks (600, not recorded). As Bowser's kFuel, his row group 12.
static const struct { u32 id; u32 full, low, drain, back; } kLzFuel[2] = { { 0x30u, 6, 7, 8, 9 }, { 0x31u, 10, 11, 12, 13 } };
static void lizardon_fuel_step(World *w, Entity *e, bool drain)
{
    for (u32 i = 0; i < 2; i++) {
        f32 *v = koopa_fuel(e, kLzFuel[i].id);
        if (!v) continue;
        f32 full = koopa_n(w, e, kLzFuel[i].full), low = koopa_n(w, e, kLzFuel[i].low), t = koopa_n(w, e, drain ? kLzFuel[i].drain : kLzFuel[i].back);
        if (t <= 0.0F) continue;
        f32 step = (full - low) / t;
        *v = drain ? (*v - step < low ? low : *v - step) : (*v + step > full ? full : *v + step);
    }
}

void sm4sh_msc_s4x_init(World *w, Entity *e)
{
    if (who(w, e) == X_LIZARDON) {
        Sm4shExt *x = sm4sh_ext(e);
        for (u32 i = 0; i < 2; i++) x->mw.ifloat_id[6 + i] = kLzFuel[i].id + 1u, x->mw.ifloat[6 + i] = koopa_n(w, e, kLzFuel[i].full);
        return;
    }
    if (who(w, e) == X_KOOPA) {
        Sm4shExt *x = sm4sh_ext(e);
        for (u32 i = 0; i < 2; i++) x->mw.ifloat_id[6 + i] = kFuel[i].id + 1u, x->mw.ifloat[6 + i] = koopa_n(w, e, kFuel[i].full);
        return;
    }
    if (who(w, e) == X_WIIFIT) {   // (Deep Breathing's instance float 0x2F, the game code's: 1.0, so the breath's ring runs at rate 1; sp_wiifit_lw_p40 390 `17: 0 2f -> 1.0`; claim sm4sh.wiifit.deep-breathing)
        Sm4shExt *x = sm4sh_ext(e);
        x->mw.ifloat_id[7] = 0x2Fu + 1u;
        x->mw.ifloat[7] = 1.0F;
        return;
    }
    if (who(w, e) == X_MURABITO) {   // (Balloon Trip's balloons, instance int 0x85: 2, the first read of sp_murabito_hi_ground 400; claim sm4sh.murabito.balloon-trip)
        sm4sh_work_int_set(w, e, 0x10000085u, 2);
        return;
    }
    if (!sm4sh_msc_s4x_robin(w, e)) return;
    Sm4shExt *x = sm4sh_ext(e);
    for (u32 i = 0; i < SM_ARRAY_COUNT(kRobinUses); i++) {
        for (u32 k = 0; k < S4_MSC_IINT; k++)
            if (x->mw.iint_id[k] == 0 || x->mw.iint_id[k] == kRobinUses[i].id) {
                x->mw.iint_id[k] = kRobinUses[i].id;
                x->mw.iint[k] = kRobinUses[i].v;
                break;
            }
    }
    x->mw.ifloat_id[7] = 0x2Fu + 1u;   // (Arcfire's uses: SpecialS's main takes one off float 0x2F and drops the tome at 0; sp_reflet_s_empty: six fires, the seventh fails)
    x->mw.ifloat[7] = 6.0F;
    // the books' and the sword's timers start full (sp_reflet_recharge's raw dump at its first tick: 720, 2400, 480, 600, 720; sm4sh_msc_s4x_tick)
    for (u32 i = 0; i < RB_N; i++) sm4sh_work_int_set(w, e, kBooks[i].timer, (s32)robin_p14(w, e, kBooks[i].again));
}

static const u32 kPkOut = 0x10FF0001u;   // (the engine's own: Ness's / Lucas's article 0 counted out, no MSC id; sm4sh_msc_sys_s4x vet_sys)
// The absorbers' engine-own ints (no MSC id; sm4sh_msc_s4x_absorbed): Oil Panic's units' damage and the spill's (x 1000), PSI Magnet's heals waiting
// (ticks left, the heal x 1000)
static const u32 kOilUnit = 0x10FF0010u, kOilTotal = 0x10FF0013u;
#define AB_HEAL_SLOTS 3u
#define AB_HEAL_DELAY 15
#define AB_LIFEUP_SE 0x00000012u      // snd_se_common_LifeUp
#define AB_LIFEUP_FX 0x01000035u      // the common bank's heal sparkle
#define AB_LIFEUP_FX_SIZE 0.8F
#define AB_NESS_HUM_SE 0x000F003Du    // snd_se_Ness_Special_L01
#define AB_LUCAS_HUM_SE 0x001D0045u   // snd_se_Lucas_Special_L01
static const u32 kHealWait = 0x10FF0020u, kHealAmount = 0x10FF0024u;

// A column of the running special's vl row (sm4sh_work_float's kind 0x08).
static f32 col(World *w, Entity *e, u32 k) { return sm4sh_work_float(w, e, 0x08000000u | k); }

static void koopajr_kinetic(World *w, Entity *e, u32 type);
static void rosetta_launch_kinetic(World *w, Entity *e, u32 type);
static void rosetta_launch_step(World *w, Entity *e);
static void judge_self_damage(World *w, Entity *e);
static void gw_bucket(World *w, Entity *e);
static bool mii_vortex(const World *w, const Entity *e);
static void absorber_set(World *w, Entity *e, bool on);

// Villager's flight across one native call (the pre hook in sm4sh_msc_sys_s4x saves it, the post hook reads it; nothing outlives the call).
static bool s_fly;
// Bowser Jr.'s kart speed across one change of kinetic type (the pre hook saves the stop and gravity energies, koopajr_kart reads them)
static f32 s_kart_v[2], s_kart_motion;
static bool s_kart_grav;
static f32 s_fly_v[2];
static u32 s_fly_type;

// Robin's statuses, relative to SpecialN (0x152).
enum { R_HI = 2, R_LW = 3, R_NHOLD = 5, R_HI2 = 10, R_LW_CAPTURE = 0xC };
// Palutena's Warp.
enum { P_WARP = 10 };


// Each tick before the motion advances. Elwind's gusts: the game script's ON_FLAG 0x2100000E (SpecialHi frame 7, SpecialHi2 frame 16) puts
// him in the air on the next tick with the gust's speed, set by the game's code, not the MSC (sp_reflet_hi_one 388 and 408, hi_air 400 and 420;
// claim sm4sh.reflet.elwind-gust): the first up at column 6 (2.0) plus 0.4 (column 4) of the vertical speed he had, forward at column 2 (0.6); the
// second up at column 8 (2.9), forward at column 7 (0.2), whatever he had. Gravity and the stick's air control move him from there.
void sm4sh_msc_s4x_exec(World *w, Entity *e)
{
    int f = who(w, e);
    // Palutena's Warp end in the air: the stop energy brakes by column 2 (0.03) while it is above her air speed (0.91), by her air friction (0.01)
    // under it (sp_palutena_hi_air 424 .. 434: 1.2374 down by 0.03 to 0.9074, then 0.01 a tick; claim sm4sh.palutena.warp)
    if (f == X_PALUTENA && rel(w, e) == P_WARP + 1 && e->situation != SM_GROUND) {
        Sm4shEnergy *st = &sm4sh_ext(e)->en[S4_KE_STOP];
        f32 v = st->speed[0] < 0.0F ? -st->speed[0] : st->speed[0];
        st->brake[0] = v > sm4sh_fp(w, e, SM4SH_FP_AIR_SPEED) ? col(w, e, 2) : sm4sh_fp(w, e, SM4SH_FP_AIR_FRICTION);
    }
    if (f == X_ROSETTA) sm4sh_grav_exec(w, e);   // (Gravitational Pull's box takes what came into it: sm4sh_weapon.c)
    // Charizard's Flamethrower (0x152): the hold's frame count, status int 2, is the game's code: from the loop's second tick (int 4 == 1, set by
    // the main as the start's motion ends) it counts one a tick, and the main ends the hold once B is up and the count is past the row's minimum
    // (int param 0x15000005, 25): sp_lizardon_n_hold's systrace reads 0 at 397 (the loop's first tick), 1 at 398 .. 0x2B at 440, B up, int 4 -> 2
    // (claim sm4sh.lizardon.flame-count)
    if (f == X_LIZARDON && rel(w, e) == 0 && sm4sh_work_int(w, e, 0x11000004u) == 1) {
        const s32 n = sm4sh_work_int(w, e, 0x11000002u) + 1;
        sm4sh_work_int_set(w, e, 0x11000002u, n);
        // (and the flames: the game's code raises flag 0x21000010 on the count's 1st tick and every column 14 (7) after, which the main's
        // script_2263 lowers to make one, ArticleModule 0x2718; the fuel drains each tick of it: sp_lizardon_n_flame 468, 475 .. 517; claim
        // sm4sh.lizardon.flame)
        const s32 every = (s32)col(w, e, 14);
        if (every > 0 && (n - 1) % every == 0) sm4sh_work_flag_set(w, e, 0x21000010u, true);
        lizardon_fuel_step(w, e, true);
        // (the flame's roar, Special_N01, is the game code's too: one transient tone on the count's 4th tick, held through the loop's passes and
        // ended with the loop's motion (sp_lizardon_n_flame 471, the mix loud from 470 to the end's 524; claim sm4sh.lizardon.flame-sound))
        if (n == 4) sm4sh_sound_play(w, e, 0x00200040u, S4SE_F_TRANSIENT, 0);
    } else if (f == X_LIZARDON && rel(w, e) != 0) lizardon_fuel_step(w, e, false);
    // Rock Smash's rock breaks at his frame 26 (its status 1) and its break motion's sound script plays Special_L01 on its first frame; the rock
    // is a prop here (divergence sm4sh.lizardon.rock-stones), so its tone goes out as his on the tick after (sp_lizardon_n_flame 327)
    if (f == X_LIZARDON && rel(w, e) == 3 && sm4sh_cext(e)->frame == 26.0F) sm4sh_sound_play(w, e, 0x0020003Bu, 0, 0);
    if (f == X_MURABITO) {   // (Balloon Trip's time runs down through the flight's statuses: 0x154, 0x15F and the flap 0x160)
        sm4sh_pocket_exec(w, e);   // (and the Pocket's catch box takes what came into it: sm4sh_weapon.c)
        s32 r = rel(w, e);
        if (r == 2 || r == 0xD || r == 0xE)
            sm4sh_work_float_set(w, e, 0x31u, sm4sh_work_float(w, e, 0x31u) - 1.0F);
    }
    // Bowser Jr.'s jump out of the car (kinetic type 0x73) holds its rise for column 8 (10) frames, then slows by column 9 (0.1) a tick
    if (f == X_KOOPAJR && sm4sh_cext(e)->kinetic_type == 0x73)
        sm4sh_gravity_accel(e, sm4sh_cext(e)->status_frame >= (u32)col(w, e, 8) ? col(w, e, 9) : 0.0F);
    if (f != X_ROBIN) return;
    Sm4shExt *x = sm4sh_ext(e);
    s32 r = rel(w, e);
    // Nosferatu's drain on the ground (0x15E, kinetic type 6): its status int 0xA (column 5, 10, set by its main) counts down a frame at a time, the
    // gravity energy held at 0; from 0 the energy counts down by column 4 (0.4) of his gravity under the standing Robin, as the start's does (the
    // game's code: sp_reflet_lw_hit 430 .. 439 the int 9 .. 0, 440 -0.0356, 441 -0.0712; claim sm4sh.reflet.nosferatu)
    if (r == R_LW_CAPTURE && e->situation == SM_GROUND && x->status_frame > 0) {
        Sm4shEnergy *g = &x->en[S4_KE_GRAVITY];
        if (x->mw.sint[0xA] > 0) x->mw.sint[0xA]--, g->speed[1] = 0.0F;
        else {   // (to his fall speed, 1.5: 482)
            f32 v = g->speed[1] - col(w, e, 4) * sm4sh_fp(w, e, SM4SH_FP_GRAVITY), lim = -sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED);
            g->speed[1] = v < lim ? lim : v;
        }
    }
    if ((r == R_HI || r == R_HI2) && sm4sh_sflag(x, 0xE)) {
        sm4sh_sflag_set(x, 0xE, false);
        f32 lr = (f32)e->posture.facing;
        f32 vy = r == R_HI ? col(w, e, 6) + col(w, e, 4) * x->en[S4_KE_GRAVITY].speed[1] : col(w, e, 8);
        f32 vx = (r == R_HI ? col(w, e, 2) : col(w, e, 7)) * lr;
        if (e->situation == SM_GROUND) sm4sh_set_situation(w, e, SM_AIR);
        for (int i = 0; i < S4_KE_COUNT; i++)
            if (i == S4_KE_MOTION || i == S4_KE_STOP) {
                sm4sh_energy_enable(e, i, false);
                x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
            }
        sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, vy);
        sm4sh_energy_reset(w, e, S4_KE_CONTROL, -1, vx, 0.0F);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
    }
}

// After the status's main. Elwind's first gust goes on to the second (0x15C) when SpecialHi's script sets ON_FLAG 0x2100000F (frame 11), with no
// second press: the game's code changes the status, the MSC does not (sp_reflet_hi_one 391; claim sm4sh.reflet.elwind-gust).
//
// Thunder's charge (0x157, SpecialNHold) is the game's code too: it counts the frames held from the level's own start (a stored level resumes from
// its threshold), and at the Thunder row's columns 1 / 2 / 3 (30, 100, 160) raises the level (instance int 0x85, which the MSC reads); at the last
// level the charge is kept and he stands (Wait, Fall in the air) on that tick (sp_reflet_n_tap: levels at 417 / 487, Wait at 547; n_store: stored
// at level 1 after 33 frames, resumed at 507, full at 637 = 130 frames on; claim sm4sh.reflet.thunder-charge).
static const u32 kThunderLevel = 0x10000085u, kThunderCount = 0x10FF0085u;   // (the second is the engine's own counter: no MSC id)

static f32 thunder_threshold(World *w, Entity *e, s32 lv) { return lv <= 0 ? 0.0F : col(w, e, (u32)(lv > 3 ? 3 : lv)); }

void sm4sh_msc_s4x_main(World *w, Entity *e)
{
    if (who(w, e) == X_GAMEWATCH) judge_self_damage(w, e), gw_bucket(w, e);
    if (mii_vortex(w, e)) {   // (the vortex's absorber: on in 0x16B, kept into 0x16C by sm4sh_msc_s4x_absorber_keeps)
        bool on = rel(w, e) == 0x19 || (rel(w, e) == 0x1A && e->hit.reflect.mode == SM_RFL_ABSORB);
        if (on != (e->hit.reflect.mode == SM_RFL_ABSORB)) absorber_set(w, e, on);
    }
    // Kirby's Stone in the air (0x175, its own energies): from its second tick it falls at his down special row's column 6 (4.5) a tick, shown on
    // that tick and moving him from the next (sp_kirby_lw_air 421: -4.5 at 8.686, 422: 4.186, 423 on the floor)
    if (who(w, e) == X_KIRBY && rel(w, e) == 0x23 && e->situation != SM_GROUND && sm4sh_cext(e)->status_frame == 1) {
        sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, -col(w, e, 6));
        sm4sh_gravity_accel(e, 0.0F);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        return;
    }
    // (landed, the Stone's ground form (the MSC's motion change on the tick after the landing) stops the fall: sp_kirby_lw_air 423 -4.5, 424 0)
    if (who(w, e) == X_KIRBY && rel(w, e) == 0x23 && e->situation == SM_GROUND && sm4sh_cext(e)->motion_changed && sm4sh_cext(e)->en[S4_KE_GRAVITY].speed[1] != 0.0F) {
        Sm4shExt *xk = sm4sh_ext(e);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, false);
        xk->en[S4_KE_GRAVITY].speed[0] = xk->en[S4_KE_GRAVITY].speed[1] = 0.0F;
        return;
    }
    if (!sm4sh_msc_s4x_robin(w, e)) return;
    Sm4shExt *x = sm4sh_ext(e);
    s32 r = rel(w, e);
    if (r == R_HI && sm4sh_sflag(x, 0xF) && x->next_status < 0) x->next_status = sm4sh_char(w, e)->msc_first + R_HI2;
    if (r == R_NHOLD && x->next_status < 0) {
        s32 lv = sm4sh_work_int(w, e, kThunderLevel);
        if (x->status_frame == 0) sm4sh_work_int_set(w, e, kThunderCount, (s32)thunder_threshold(w, e, lv));
        s32 n = sm4sh_work_int(w, e, kThunderCount);
        if (lv < 3 && (f32)n >= thunder_threshold(w, e, lv + 1)) {
            sm4sh_work_int_set(w, e, kThunderLevel, ++lv);
            if (lv >= 3) x->next_status = e->situation == SM_GROUND ? S4ST_WAIT : S4ST_FALL;
        }
        sm4sh_work_int_set(w, e, kThunderCount, n + 1);
    }
}

// After the shared table ran a native. KineticModule::change_kinetic (sys 0x10 0) to Robin's special kinetic types: in the air 0xA (Thunder,
// Elwind) and 0x64 (Nosferatu) keep gravity and the stop energy only, the horizontal speed carried in the stop energy braking by the air friction
// (the probe's enabled mask 250; sp_reflet_n_air 392, hi_air 392, lw_air 392); on the ground Nosferatu's 0x65 has gravity on too (mask 250: the
// gravity energy counts down -0.0356 a tick under the standing Robin, sp_reflet_lw_miss 381 ..). Elwind's and Nosferatu's air start keeps 0.3 of
// the vertical speed (their rows' column 1), Nosferatu falls at 0.4 of his gravity (its column 4) (claim sm4sh.reflet.special-kinetics).
// A special's air type that keeps gravity and the stop energy only (the probe's mask 250): the horizontal speed it had goes on in the stop energy,
// braking by the air friction, no stick control (Robin's 0xA / 0x64, claim sm4sh.reflet.special-kinetics; Bowser's air Flying Slam's 0xA)
static void air_stop_carry(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    f32 vx = x->en[S4_KE_CONTROL].speed[0] + x->en[S4_KE_STOP].speed[0] + x->en[S4_KE_MOTION].speed[0];
    sm4sh_energy_enable(e, S4_KE_CONTROL, false);
    sm4sh_energy_enable(e, S4_KE_MOTION, false);
    x->en[S4_KE_CONTROL].speed[0] = x->en[S4_KE_CONTROL].speed[1] = 0.0F;
    x->en[S4_KE_MOTION].speed[0] = x->en[S4_KE_MOTION].speed[1] = 0.0F;
    sm4sh_energy_reset(w, e, S4_KE_STOP, 0, vx, 0.0F);
    x->en[S4_KE_STOP].brake[0] = sm4sh_fp(w, e, SM4SH_FP_AIR_FRICTION);
    sm4sh_energy_enable(e, S4_KE_STOP, true);
    sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
}

// The veterans' kinetic types the game's code holds (PB-S4-SPECIALS2; claim sm4sh.vet.kinetics), from change_kinetic or a status's init_settings.
static void vet_kinetic(World *w, Entity *e, int f, u32 type)
{
    Sm4shExt *x = sm4sh_ext(e);
    f32 g = sm4sh_fp(w, e, SM4SH_FP_GRAVITY);
    // Link's air Spin Attack (0x64): the gravity energy up at his up special row's column 3 (2.4), falling by column 4 (0.55) of his gravity
    // (sp_link_hi_air 392: 2.4, then 0.0528 less a tick)
    if (f == X_LINK && type == 0x64 && e->situation != SM_GROUND) {
        sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, col(w, e, 3));
        sm4sh_gravity_accel(e, g * col(w, e, 4));
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
    }
    // Bowser's air Flying Slam (0x15D, type 0xA): gravity and the carried speed braking by his air friction (sp_koopa_s_air 392: 0.05, 0.0425 ..)
    if (f == X_KOOPA && type == 0xA && e->situation != SM_GROUND) air_stop_carry(w, e);
    // (and Link's air Gale Boomerang, 0x153: the same, sp_link_s_air 314: 0.05 in the stop energy, 0.0462 .. ; mask 250)
    if (f == X_LINK && type == 0xA && rel(w, e) == 1 && e->situation != SM_GROUND) air_stop_carry(w, e);
    // Wario's Corkscrew asks for its own energies (0x32) and the game's code sets them. Its start (0x154): on the ground type 6, the gravity energy
    // showing his up special row's column 1 (-0.9) unused; in the air gravity and the stop energy (as 0xA), the vertical speed -0.9 more and rising by
    // column 2 (0.01) a tick (sp_wario_hi_ground 380, hi_air 392: 1.1386 -> 0.1466, 0.1566 ..). The spin (0x16E) is the root motion alone (type 0x12:
    // 0.5681, 1.9257 .. up, sp_wario_hi_ground 386, the same in the air)
    if (f == X_WARIO && type == 0x32 && rel(w, e) == 2) {
        if (e->situation == SM_GROUND) {
            sm4sh_change_kinetic(w, e, S4KT_SPECIAL_GROUND);
            x->en[S4_KE_GRAVITY].speed[0] = 0.0F, x->en[S4_KE_GRAVITY].speed[1] = col(w, e, 1);
        } else {
            air_stop_carry(w, e);
            x->en[S4_KE_GRAVITY].speed[1] += col(w, e, 1);
            sm4sh_gravity_accel(e, -col(w, e, 2));
        }
    }
    if (f == X_WARIO && type == 0x32 && rel(w, e) == 0x1C) sm4sh_change_kinetic(w, e, 0x12);
    // the ride (0x164, type 0x33): every energy off, in the air, his place the bike's (sm4sh_art_vet.c bike_carry; sp_wario_s_ground 399 ..: the probe's
    // mask 64, ground 0)
    if (f == X_WARIO && type == 0x33) {
        for (int i = 0; i < S4_KE_COUNT; i++)
            if (i != S4_KE_DAMAGE && i != S4_KE_JOSTLE) {
                sm4sh_energy_enable(e, i, false);
                x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
            }
        if (e->situation != SM_AIR) sm4sh_set_situation(w, e, SM_AIR);
    }
    // Luigi's air Super Jump Punch start (0x154, type 0x41): gravity at his up special row's column 11 (0.05) and the stop energy, no stick, no root
    // motion (sp_luigi_hi_air 392 .. 396: 1.1689, 1.1189 ..; the probe's mask 250)
    if (f == X_LUIGI && type == 0x41 && e->situation != SM_GROUND) {
        air_stop_carry(w, e);
        sm4sh_gravity_accel(e, col(w, e, 11));
    }
    // its rise (0x42, from the frame its script names): the root motion alone, the vertical speed it had shown on the change's tick; out of the air
    // start (mw.sit0: the situation the special began in), whose type had the motion energy off, its first step spans the change's frame too (sp_luigi_hi_air 399: 0.8189, then 15.44, the
    // animation from frame 6 to 8; the ground start's runs on, sp_luigi_hi_ground)
    if (f == X_LUIGI && type == 0x42) {
        sm4sh_change_kinetic(w, e, 0x12);
        x->en[S4_KE_MOTION].mul_x = 1.0F;
        if (x->mw.sit0 != 0) x->trans = sm4sh_trans_at(w, e, x->motion, x->frame - x->rate);
    }
    // the fall after the drop (0x15D, type 0x6B): his gravity with the fall speed's limit lifted to the row's column 4 (1.5) (sp_luigi_hi_ground 436:
    // -1.25, -1.325, -1.4 to the landing; the limit itself is not reached by the recording)
    if (f == X_LUIGI && type == 0x6B && e->situation != SM_GROUND) x->en[S4_KE_GRAVITY].stable[1] = col(w, e, 4);
    // Kirby's air Stone start (0x155, type 0xC): nothing moves him, every energy off (sp_kirby_lw_air 392 .. 419: the probe's mask 248, still
    // at 8.686 for 28 ticks); the Stone (0x175) falls from it (sm4sh_msc_s4x_main)
    if (f == X_KIRBY && type == 0xC) {
        for (int i = 0; i < S4_KE_COUNT; i++)
            if (i != S4_KE_DAMAGE && i != S4_KE_JOSTLE) {
                sm4sh_energy_enable(e, i, false);
                x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
            }
    }
    // Ness's air PK Thunder (0x154, type 0x65; its control status 0x15A, type 0x66): gravity at his up special row's column 4 (0.017), held while
    // the hold's counter (int 4) runs (KineticModule 0xC / 0xB on it, script_2284) (the sweep's ness sp_hi_air 415 .. 446: -0.017 held to 442,
    // then -0.034, -0.051 ..; his own gravity is 0.077: claim sm4sh.ness.thunder-hover)
    if (f == X_NESS && (type == 0x65 || type == 0x66) && e->situation != SM_GROUND) sm4sh_gravity_accel(e, col(w, e, 4));
    (void)x;
}

void sm4sh_msc_sys_s4x_post(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    (void)ret;
    World *w = c->w;
    Entity *e = c->e;
    int vf = who(w, e);
    // Mr. Game & Watch's bucket in the air (0x159, change_kinetic(0x65); claim sm4sh.gamewatch.bucket-air): the fall stops (the gravity energy's speed
    // 0) and falls again by his down special row's column 2 (0.04) a tick, to column 3 (1.2); the control energy off, the carried horizontal speed in
    // the stop energy braking by the air (s4a_gw_oil_air 405: the jump's 0.6967 -> 0, then -0.04, -0.08 .. -0.92 at 428; the probe's mask 250)
    if (vf == X_GAMEWATCH && id == 0x10 && n >= 2 && a[0] == 0 && a[1] == 0x65 && rel(w, e) == 7 && e->situation != SM_GROUND) {
        Sm4shExt *x = sm4sh_ext(e);
        air_stop_carry(w, e);
        sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, 0.0F);
        sm4sh_gravity_accel(e, col(w, e, 2));
        x->en[S4_KE_GRAVITY].stable[1] = col(w, e, 3);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        return;
    }
    if (vf >= X_LINK) {
        // Ike's Quick Draw end (0x15E): the stop energy its reset gives (0.38 of the dash's speed) brakes by twice the reset's usual brake, 0.088
        // a tick (sp_ike_s_hold 421 .. 430: 1.6302, 1.5422 ..; fitted, the game's code); on the floor only: the air end brakes by the reset's own
        // (sp_ike_s_air 416 ..: 1.2027, 1.1937 .., 0.009 a tick)
        if (vf == X_IKE && id == 0x10 && n >= 2 && a[0] == 0xE && a[1] == S4_KE_STOP && rel(w, e) == 12 && e->situation == SM_GROUND)
            sm4sh_ext(e)->en[S4_KE_STOP].brake[0] *= 2.0F;
        if (id == 0x10 && n >= 2 && a[0] == 0) vet_kinetic(w, e, vf, a[1]);
        if (id == 0x18 && n >= 3 && a[0] == 5 && a[2] != 0xFFFFFFFFu) vet_kinetic(w, e, vf, a[2]);
        return;
    }
    if (who(w, e) == X_MURABITO) {   // (Balloon Trip's types: below)
        u32 t = id == 0x10 && n >= 2 && a[0] == 0 ? a[1] : id == 0x18 && n >= 3 && a[0] == 5 ? a[2] : 0;
        if (((t == 0x32 || t == 0x11) && rel(w, e) == 9) || (t == 0x33 && rel(w, e) == 10)) {
            // Lloid Rocket's boarding and ride (claim sm4sh.murabito.rocket-ride): the boarding (0x15B: 0x32, then its main's 0x11) the boarding motion's
            // root motion alone (the probe's mask 17: the motion and damage energies; sp_murabito_s_hold 396 .. 419), 0x33 nothing of his own: the
            // rocket carries him (sm4sh_weapon.c)
            Sm4shExt *x = sm4sh_ext(e);
            for (int i = 0; i < S4_KE_COUNT; i++)
                if (i != S4_KE_DAMAGE && i != S4_KE_JOSTLE) {
                    sm4sh_energy_enable(e, i, false);
                    x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
                }
            if (e->situation == SM_GROUND) sm4sh_set_situation(w, e, SM_AIR);
            if (t != 0x33) {
                sm4sh_energy_reset(w, e, S4_KE_MOTION, -1, 0.0F, 0.0F);
                sm4sh_energy_enable(e, S4_KE_MOTION, true);
            }
            return;
        }
        if (t && t != 0x64 && t != 0x65 && s_fly) {   // (out of the flight, the landing: what carries on is the speed that moved him, not the stick's shown part; hi_air 492)
            Sm4shExt *x = sm4sh_ext(e);
            f32 sp = x->pad.stick[0] * col(w, e, 15);
            for (int i = 0; i < S4_KE_COUNT; i++)
                if (i != S4_KE_JOSTLE && x->en[i].speed[0] == s_fly_v[0] && s_fly_v[0] != 0.0F) x->en[i].speed[0] -= sp;
            return;
        }
        if (t == 0x64 || t == 0x65) {
            Sm4shExt *x = sm4sh_ext(e);
            f32 vx = x->en[S4_KE_CONTROL].speed[0] + x->en[S4_KE_STOP].speed[0];
            f32 vy = t == 0x65 ? col(w, e, 3) : (x->en[S4_KE_GRAVITY].speed[1] + x->en[S4_KE_CONTROL].speed[1]) * col(w, e, 1);
            if (s_fly) vx = s_fly_v[0];
            if (t == 0x65 && s_fly_type != t) vx = 0.0F;   // (the flight starts at rest across: hi_air 400, after the air start's flicker)
            if (s_fly && s_fly_type == t) vy = s_fly_v[1];   // (already flying in that type: the flight's next status keeps its speed, hi_ground 400; the air start's 0x64 into 0x65 takes 2.0, hi_air 400)
            for (int i = 0; i < S4_KE_COUNT; i++)
                if (i == S4_KE_MOTION || i == S4_KE_GRAVITY || i == S4_KE_STOP) {
                    sm4sh_energy_enable(e, i, false);
                    x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
                }
            if (e->situation == SM_GROUND) sm4sh_set_situation(w, e, SM_AIR);
            Sm4shEnergy *ce = &x->en[S4_KE_CONTROL];
            ce->reset = S4_ENERGY_OWN;
            ce->speed[0] = vx, ce->speed[1] = vy;
            sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        }
        return;
    }
    if (who(w, e) == X_ROSETTA) {   // (Launch Star's types, from change_kinetic or a status's init_settings)
        u32 t = id == 0x10 && n >= 2 && a[0] == 0 ? a[1] : id == 0x18 && n >= 3 && a[0] == 5 ? a[2] : 0;
        if (t >= 0x66 && t <= 0x69) rosetta_launch_kinetic(w, e, t);
        return;
    }
    if (who(w, e) == X_KOOPAJR) {   // (Abandon Ship's types, from change_kinetic or a status's init_settings)
        if (id == 0x10 && n >= 2 && a[0] == 0) koopajr_kinetic(w, e, a[1]);
        if (id == 0x18 && n >= 3 && a[0] == 5) koopajr_kinetic(w, e, a[2]);
        return;
    }
    // Palutena's Warp end (0x15D): the stop energy its init turns on (sys 0x10 0xB 3) with half the warp's speed brakes by her ground friction
    // (0.068) on the floor and by her up special row's column 2 (0.03) in the air (sp_palutena_hi_side 412 .., hi_air 424 ..; claim sm4sh.palutena.warp)
    if (who(w, e) == X_PALUTENA && id == 0x10 && n >= 2 && a[0] == 0xB && a[1] == S4_KE_STOP && rel(w, e) == P_WARP + 1) {
        Sm4shEnergy *st = &sm4sh_ext(e)->en[S4_KE_STOP];
        st->brake[0] = e->situation == SM_GROUND ? sm4sh_fp(w, e, SM4SH_FP_GROUND_FRICTION) : col(w, e, 2);
        st->brake[1] = 0.0F;
        st->stable[0] = st->stable[1] = 0.0F;   // (braking down to rest)
        return;
    }
    // The Warp's air start (0x154, kinetic type 0x64): gravity at her up special row's column 2 (0.03) and the stop energy, no stick control (the
    // probe's mask 90; sp_palutena_hi_air 392 .. 406: 0.3729 falling 0.03 a tick; the init's own division by column 1 is the MSC's)
    if (who(w, e) == X_PALUTENA && id == 0x10 && n >= 2 && a[0] == 0 && a[1] == 0x64 && rel(w, e) == 2) {
        Sm4shExt *x = sm4sh_ext(e);
        sm4sh_energy_enable(e, S4_KE_CONTROL, false);
        sm4sh_energy_enable(e, S4_KE_MOTION, false);
        x->en[S4_KE_CONTROL].speed[0] = x->en[S4_KE_CONTROL].speed[1] = 0.0F;
        sm4sh_gravity_accel(e, col(w, e, 2));
        sm4sh_energy_enable(e, S4_KE_STOP, true);
        return;
    }
    if (!w || !sm4sh_msc_s4x_robin(w, e) || id != 0x10 || n < 2 || a[0] != 0) return;
    Sm4shExt *x = sm4sh_ext(e);
    u32 type = a[1];
    s32 r = rel(w, e);
    f32 g = sm4sh_fp(w, e, SM4SH_FP_GRAVITY);
    if ((type == 0xA || type == 0x64) && e->situation != SM_GROUND) {
        air_stop_carry(w, e);
        if ((r == R_HI || r == R_LW) && x->status_frame == 0) x->en[S4_KE_GRAVITY].speed[1] *= col(w, e, 1);
        if (r == R_LW) sm4sh_gravity_accel(e, g * col(w, e, 4));
    } else if (type == 0x65 && r == R_LW) {
        sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, 0.0F);
        sm4sh_gravity_accel(e, g * col(w, e, 4));
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
    }
}

// After a status change's shift (the new status's pre, main and init ran). Palutena's Warp (0x15C, SpecialHi + 8): the game's code sends her along
// the stick at her up special row's column 8 (3.5) a tick in the stop energy alone, straight up with the stick let go, the motion held; she is
// intangible through it, and leaves the ground unless the warp runs along it (sp_palutena_hi_ground 395: (0, 3.5) and in the air; hi_side: (3.5, 0)
// on the floor; hi_air: (2.4749, 2.4749) for the stick at (1, 1); claim sm4sh.palutena.warp). Its end's MSC (0x15D's init) halves what is left.

// Mr. Game & Watch's Judge (claim sm4sh.gamewatch.judge): SpecialS's main (gamewatch.mscsb script_2274) plays the motion in status int 0x11000002 on
// the ground and 0x11000003 in the air, which no MSC writes: the game's own code rolls the number as the status starts. Here: after the pre's
// init_settings (which clears the status ints), a number 1 .. 9 weighted by his side special row's columns 2 .. 10 (1 each; the custom variants
// skew them), with no memory of the last (SSBWiki: Smash 4 dropped Brawl's no-repeat rule, 1/9 each); its motions are SpecialS1 .. 9 (0x21B + 4 (n - 1))
// and SpecialAirS1 .. 9 (0x23F + 4 (n - 1)) (s4a_gw_judge: 5, 1, 9, 2 played 0x227, 0x21B, 0x23B, 0x21F). The draw is the engine's gameplay RNG.
static const u32 kJudgeSeen = 0x10FF0003u;
static void judge_roll(World *w, Entity *e)
{
    u32 wt[9], total = 0;
    for (u32 i = 0; i < 9; i++) {
        f32 c = col(w, e, 2 + i);
        wt[i] = c <= 0.0F ? 0u : (u32)c;
        total += wt[i];
    }
    s32 num = 1;
    if (total > 0) {
        u32 r = rng_gameplay(w, entity_index(w, e), "judge", total);
        for (u32 i = 0; i < 9; i++) {
            if (r < wt[i]) {
                num = (s32)i + 1;
                break;
            }
            r -= wt[i];
        }
    }
    sm4sh_work_int_set(w, e, kJudgeSeen, 0);
    sm4sh_work_int_set(w, e, 0x11000002u, 0x21B + 4 * (num - 1));
    sm4sh_work_int_set(w, e, 0x11000003u, 0x23F + 4 * (num - 1));
}

// Judge's 1 hurts him: its game script (SpecialS1 / SpecialAirS1) puts 12 in status float 6 with its boxes on frame 15, and the game's code adds
// that to his percent (s4a_gw_judge 470: the 1, his 0 % -> 12 % at 486, frame 16; no MSC call). Taken once, on the frame after the script's.
static void judge_self_damage(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (rel(w, e) != 1 || x->sf[6] <= 0.0F) return;
    if (!sm4sh_work_int(w, e, kJudgeSeen)) {   // (seen on the frame the script set it; taken on the next)
        sm4sh_work_int_set(w, e, kJudgeSeen, 1);
        return;
    }
    sm4sh_work_int_set(w, e, kJudgeSeen, 0);
    e->fighter.percent += x->sf[6];
    if (e->fighter.percent > 999.0F) e->fighter.percent = 999.0F;
    x->sf[6] = 0.0F;
}

void sm4sh_msc_s4x_enter(World *w, Entity *e)
{
    int f = who(w, e);
    if (f == X_NONE) return;
    Sm4shExt *x = sm4sh_ext(e);
    // Balloon Trip's time (instance float 0x31, which the flight's MSC reads and ends at 0): his up special row's column 18 (420) when it starts,
    // one less each tick of the flight (sp_murabito_hi_ground 400: 400.0, then 399.5 .. falling 1 a tick; claim sm4sh.murabito.balloon-trip)
    if (f == X_MURABITO && rel(w, e) == 2) sm4sh_work_float_set(w, e, 0x31u, col(w, e, 18));
    if ((f == X_NESS || f == X_LUCAS) && rel(w, e) == 0) sm4sh_work_int_set(w, e, kPkOut, 0);   // (a new PK Flash / Freeze: none out yet)
    // Wario Bike (claim sm4sh.wario.bike-ride): the side special's 0x153 is the game code's choice, made after its pre and before any main: with no bike
    // out, the start that makes one (0x161; sp_wario_s_ground 380: `18: 9 -> 161`, no MSC request). The ride (0x164, from 0x161's motion end) puts the
    // bike in its drive (status 2) as it is asked for (399: the bike's `18: 9 -> 2` between Wario's request and his change)
    // With the bike still out (one he got off), the search instead (0x162, SpecialSSearch, then Wait: sp_wario_s_twice 540 `18: 9 -> 162`,
    // 579 Wait; the playtest's freeze was 0x153 left with no motion; claim sm4sh.wario.bike-search)
    if (f == X_WARIO && rel(w, e) == 1) {
        sm4sh_change_status(w, e, sm4sh_char(w, e)->msc_first + (sm4sh_art_alive(w, e, 0) ? 0x10 : 0xF));
        sm4sh_ext(e)->status_age = 1;   // (its counter goes on from 0x153's, a tick on: the probe's status frame 1 on 0x161's first record, 380)
        return;
    }
    if (f == X_WARIO && rel(w, e) == 0x15) sm4sh_art_status(w, e, 0, 5);   // (the bike's turn: above)
    if (f == X_WARIO && rel(w, e) == 0x12) {   // (his motion the drive's, SpecialSDrive 0x26D, its frame the bike's: the game's code, no MSC call; 399 ..)
        if (sm4sh_art_status_of(w, e, 0) != 2) sm4sh_art_status(w, e, 0, 2);   // (out of the turn the bike drives already: 486)
        sm4sh_change_motion(w, e, 0x26D, 0.0F, 1.0F);
    }
    if (f == X_GAMEWATCH && rel(w, e) == 1) judge_roll(w, e);
    if (f == X_PALUTENA && rel(w, e) == P_WARP) {
        f32 sx = x->pad.stick[0], sy = x->pad.stick[1], l = sm_sqrtf(sx * sx + sy * sy);
        if (l < 0.25F) sx = 0.0F, sy = 1.0F, l = 1.0F;   // (the threshold is a guess: only the stick let go and pushed fully are recorded)
        f32 v = col(w, e, 8);
        if (e->situation == SM_GROUND && sy / l <= 0.0F) sy = 0.0F, sx = sx < 0.0F ? -1.0F : 1.0F, l = 1.0F;   // (along the floor: stays on it)
        if (e->situation == SM_GROUND && sy > 0.0F) sm4sh_set_situation(w, e, SM_AIR);
        for (int i = 0; i < S4_KE_COUNT; i++)
            if (i == S4_KE_MOTION || i == S4_KE_GRAVITY || i == S4_KE_CONTROL) {
                sm4sh_energy_enable(e, i, false);
                if (i != S4_KE_GRAVITY) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;   // (gravity's off but keeps showing its last speed: hi_air 407 ..)
            }
        sm4sh_energy_reset(w, e, S4_KE_STOP, 0, v * sx / l, v * sy / l);
        Sm4shEnergy *st = &x->en[S4_KE_STOP];
        st->brake[0] = st->brake[1] = 0.0F;
        st->stable[0] = st->stable[1] = -1.0F;
        st->limit[0] = st->limit[1] = -1.0F;
        sm4sh_energy_enable(e, S4_KE_STOP, true);
    }
}

// Rosalina's Launch Star (claim sm4sh.rosetta.launch-star; the 2026-12-28 playtest, Rosalina's note 2: she never left the floor). Her up special
// row's columns (vl group 14): the start (0x154) holds her on the floor (kinetic 0x66), in the air (0x67) it keeps the jump's speed for its
// first tick, then brakes the rise by column 1 (0.5) a tick to her fall speed, her speed across x column 0 (0.66) unbraked (sp_rosetta_hi_air
// 362 .. 371: 1.948, 1.448 .. -1.2; 0.16 -> 0.106). The launch (0x15A, kinetic 0x68) flies in the stop energy alone at the speed and angle its
// MSC puts in status floats 9 and 10 (3.0 at 75 degrees from the floor ahead with the stick neutral: script_2288 lerps columns 4 .. 6 and
// takes column 9 x the stick across off column 8); each tick the speed loses column 7 (0.01) and the path bends down toward the facing by
// a turn that starts at column 10 (0.2) degrees (float 11) and grows by column 11 (0.1) a tick to column 12 (1.0) (sp_rosetta_hi 390 .. 408:
// 75.0, 74.7, 74.3 .. 59.8 degrees, 3.0 .. 2.82). The drift after it (0x15B, kinetic 0x69) loses column 14 (0.02) across and column 13 x her
// gravity (0.0682) up a tick (409 .. 453), its first tick still the launch's step. The game's code; the numbers above are all recorded.
static void rosetta_launch_step(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const f32 lr = (f32)e->posture.facing;
    f32 v = sm4sh_work_float(w, e, 0x01000009u), ang = sm4sh_work_float(w, e, 0x0100000Au), turn = sm4sh_work_float(w, e, 0x0100000Bu);
    turn += col(w, e, 11);
    if (turn > col(w, e, 12)) turn = col(w, e, 12);
    ang -= turn;
    v -= col(w, e, 7);
    if (v < 0.0F) v = 0.0F;
    sm4sh_work_float_set(w, e, 0x01000009u, v);
    sm4sh_work_float_set(w, e, 0x0100000Au, ang);
    sm4sh_work_float_set(w, e, 0x0100000Bu, turn);
    f32 sn, cs;
    sm4sh_sincos(ang * 0.0174532925F, &sn, &cs);
    x->en[S4_KE_STOP].speed[0] = v * cs * lr;
    x->en[S4_KE_STOP].speed[1] = v * sn;
}

static void rosetta_launch_kinetic(World *w, Entity *e, u32 type)
{
    Sm4shExt *x = sm4sh_ext(e);
    const s32 r = rel(w, e);
    if (!((type <= 0x67 && r == 2) || (type == 0x68 && r == 8) || (type == 0x69 && r == 9))) return;
    const f32 vx = x->en[S4_KE_CONTROL].speed[0] + x->en[S4_KE_STOP].speed[0] + x->en[S4_KE_MOTION].speed[0];
    const f32 vy = x->en[S4_KE_GRAVITY].speed[1];
    const f32 sx = x->en[S4_KE_STOP].speed[0], sy = x->en[S4_KE_STOP].speed[1];
    for (int i = 0; i < S4_KE_COUNT; i++)
        if (i != S4_KE_DAMAGE && i != S4_KE_GROUND_MOVEMENT && i != S4_KE_JOSTLE && i != S4_KE_ENV_WIND) {
            sm4sh_energy_enable(e, i, false);
            x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
        }
    if (type == 0x66) return;   // (the start on the floor: nothing moves her, sp_rosetta_hi 380 .. 389)
    if (type == 0x67) {
        sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, vy);
        sm4sh_gravity_accel(e, sm4sh_fp(w, e, SM4SH_FP_GRAVITY));   // (its first tick: her own gravity, 2.01 -> 1.948; then column 1, sm4sh_msc_s4x_kinetics)
        Sm4shEnergy *ce = &x->en[S4_KE_CONTROL];   // (across: the control energy, the stick's push off)
        ce->reset = S4_ENERGY_OWN;
        ce->speed[0] = vx * col(w, e, 0);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        return;
    }
    if (e->situation == SM_GROUND) sm4sh_set_situation(w, e, SM_AIR);
    sm4sh_energy_reset(w, e, S4_KE_STOP, 0x16, 0.0F, 0.0F);
    Sm4shEnergy *st = &x->en[S4_KE_STOP];
    st->brake[0] = st->brake[1] = 0.0F;
    st->stable[0] = st->stable[1] = -1.0F;
    st->limit[0] = st->limit[1] = -1.0F;
    st->accel[0] = st->accel[1] = 0.0F;
    if (type == 0x68) {   // (the floats the MSC set just before: speed, angle, the turn)
        f32 sn, cs, v = sm4sh_work_float(w, e, 0x01000009u);
        sm4sh_sincos(sm4sh_work_float(w, e, 0x0100000Au) * 0.0174532925F, &sn, &cs);
        st->speed[0] = v * cs * (f32)e->posture.facing;
        st->speed[1] = v * sn;
    } else {
        // (the drift: the launch's speed as its last step left it. The kinetic change before this zeroed the speed up, and the init cleared
        // floats 9 .. 11; float 7, which it keeps, is the path's angle the launch's MSC took from the speed (script_2289): the speed up
        // comes back from it and the speed across, sp_rosetta_hi 408)
        f32 sn, cs;
        sm4sh_sincos(sm4sh_work_float(w, e, 0x01000007u) * 0.0174532925F, &sn, &cs);
        st->speed[0] = sx;
        st->speed[1] = cs > 0.001F || cs < -0.001F ? sx * (f32)e->posture.facing * sn / cs : sy;
    }
    sm4sh_energy_enable(e, S4_KE_STOP, true);
}

// Bowser Jr.'s Abandon Ship kinetic types, the game's code (their numbers fall on his up special row; claim sm4sh.koopajr.abandon-kinetics):
// 0x72 the air start: gravity from column 4 (0.5) up, falling at that fraction of his gravity, no stick control (sp_koopajr_hi_air 392: 0.5,
// 0.046 a tick); 0x73 the jump out of the car: up at column 5 (3.0), held for column 8 (10) frames, then down by column 9 (0.1) a tick, the
// stick's air control at column 6 (0.6) of its acceleration up to column 7 (0.8) of his air speed (hi_ground 395 .., hi_air 407 ..: 0.048 a
// tick to 0.864); 0x74 the fall: gravity, fall speed and air friction at column 7 (0.8) of his (0.0736, 1.32, 0.012).
// Clown Kart Dash's kinetic types, the game's code on his side special row (vl group 13; Ultimate names the same row's columns
// param_special_s: back_*, dash_*, spin_turn_*; claim sm4sh.koopajr.kart-kinetics). Every type moves him in the stop energy, in world axes:
// 0x66 the ground start backs up at column 1 (1.0) a tick, unbraked (sp_koopajr_s_dash 380 .. 398); 0x68 the drive starts at column 6 (2.2) ahead
// and loses column 10 (0.005) a tick (399 ..: 2.2, 2.195 ..), a landing's 0x68 keeps the speed it has; 0x6B the drive off a ledge keeps column 23
// (0.8) of it unbraked and hops at column 24 (0.8) under the gravity of column 11 (0.08) to column 20 (2.0) down (490 ..: 1.78 -> 1.424, 0.8, 0.72
// ..); 0x6D the spin turn on the ground (the stick back: 0x15B) brakes the speed by column 32 (0.025) and caps it at column 34 (2.0) with the
// spin's root motion on top (sp_koopajr_s_turn 410 ..: 2.145, 2.0, 1.975 ..); 0x6E the spin in the air brakes it by column 33 (0.01) with the
// root motion and the fall capped at column 36 (1.5) (sp_koopajr_s_dash 536 ..)
static void koopajr_kart(World *w, Entity *e, u32 type)
{
    Sm4shExt *x = sm4sh_ext(e);
    f32 lr = (f32)e->posture.facing, vx = s_kart_v[0], vy = s_kart_v[1];
    bool grav = s_kart_grav;
    for (int i = 0; i < S4_KE_COUNT; i++)
        if (i != S4_KE_DAMAGE && i != S4_KE_GROUND_MOVEMENT && i != S4_KE_JOSTLE && i != S4_KE_ENV_WIND) {
            sm4sh_energy_enable(e, i, false);
            x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
        }
    Sm4shEnergy *st = &x->en[S4_KE_STOP];
    if (type == 0x66) {
        sm4sh_energy_reset(w, e, S4_KE_STOP, 0x16, -col(w, e, 1) * lr, 0.0F);
    } else if (type == 0x68) {
        sm4sh_energy_reset(w, e, S4_KE_STOP, 0x16, vx * lr > 0.0F ? vx : col(w, e, 6) * lr, 0.0F);
        st->brake[0] = col(w, e, 10);
    } else if (type == 0x6B) {
        sm4sh_energy_reset(w, e, S4_KE_STOP, 0x16, vx * col(w, e, 23), 0.0F);
        sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, col(w, e, 24));
        sm4sh_gravity_accel(e, col(w, e, 11));
        x->en[S4_KE_GRAVITY].stable[1] = col(w, e, 20);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
    } else if (type == 0x6D || type == 0x6E) {
        sm4sh_energy_reset(w, e, S4_KE_STOP, 0x16, vx, 0.0F);
        st->brake[0] = col(w, e, type == 0x6D ? 32 : 33);
        if (type == 0x6D) st->limit[0] = col(w, e, 34);   // (braked, then capped: 2.145 -> 2.0 -> 1.975)
        sm4sh_energy_reset(w, e, S4_KE_MOTION, type == 0x6D ? 2 : 4, 0.0F, 0.0F);
        sm4sh_energy_enable(e, S4_KE_MOTION, true);
        if (type == 0x6E && sm4sh_work_flag(w, e, 0x2100001Au)) {
            // (its second half, the spin's game script's flag 0x21000019 seen: 0x6E again takes the stop and root motion speeds as one, and he falls
            // by his own gravity to his own fall speed: sp_koopajr_s_dash 548 .., 1.304 - 0.405 = 0.8987, -1.5 -> -1.592 -> -1.65)
            sm4sh_energy_reset(w, e, S4_KE_STOP, 0x16, vx + s_kart_motion, 0.0F);
            st->brake[0] = col(w, e, 33);
            sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, vy);
            sm4sh_gravity_accel(e, sm4sh_fp(w, e, SM4SH_FP_GRAVITY));
            x->en[S4_KE_GRAVITY].stable[1] = sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        } else if (type == 0x6E) {
            f32 lim = col(w, e, 36);
            sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, grav ? (vy < -lim ? -lim : vy) : 0.0F);
            sm4sh_gravity_accel(e, col(w, e, 35));
            x->en[S4_KE_GRAVITY].stable[1] = lim;
            sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        }
    }
    sm4sh_energy_enable(e, S4_KE_STOP, true);
}

// The kart's power (script_2288, called by the drive's and the spin's mains: AttackModule 0x2728): 1 under column 28 (1.8) of speed ahead, from
// there up to column 29 (2.2) times at column 13 (3.5); the main reads the speed of the tick, so the hit's speed is the one used (sp_koopajr_s_dash
// 463: 1.88 ahead, 4.2 x 1.0565 = 4.437 on Fox; claim sm4sh.koopajr.kart-kinetics)
f32 sm4sh_msc_s4x_power(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    if (x->status != 0x159 && x->status != 0x15B) return 1.0F;
    f32 v = (x->en_on >> S4_KE_STOP & 1) ? x->en[S4_KE_STOP].speed[0] * (f32)e->posture.facing : 0.0F;
    f32 lo = col(w, e, 28), hi = col(w, e, 13);
    if (v < lo || hi <= lo) return 1.0F;
    return 1.0F + (col(w, e, 29) - 1.0F) * ((v - lo) / (hi - lo));
}

static void koopajr_kinetic(World *w, Entity *e, u32 type)
{
    Sm4shExt *x = sm4sh_ext(e);
    f32 g = sm4sh_fp(w, e, SM4SH_FP_GRAVITY);
    if (type == 0x66 || type == 0x68 || type == 0x6B || type == 0x6D || type == 0x6E) {
        koopajr_kart(w, e, type);
        return;
    }
    if (type == 0x76) {   // Mechakoopa's hop on the ground: up at column 0 (0.5, Ultimate's speed_y_add) under his own gravity, motion and control off
        // (sp_koopajr_lw 380: 0.5, 0.408, .. down to the floor at 390; the energies 241 -> 250; claim sm4sh.koopajr.mechakoopa-hop)
        if (e->situation == SM_GROUND) sm4sh_set_situation(w, e, SM_AIR);
        for (int i = 0; i < S4_KE_COUNT; i++)
            if (i == S4_KE_MOTION || i == S4_KE_CONTROL) {
                sm4sh_energy_enable(e, i, false);
                x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
            }
        sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, col(w, e, 0));
        sm4sh_gravity_accel(e, g);
        x->en[S4_KE_GRAVITY].stable[1] = sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED);
        sm4sh_energy_reset(w, e, S4_KE_STOP, 0, 0.0F, 0.0F);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_STOP, true);
        return;
    }
    if (type == 0x72) {
        f32 vx = x->en[S4_KE_CONTROL].speed[0] + x->en[S4_KE_STOP].speed[0];
        sm4sh_energy_enable(e, S4_KE_CONTROL, false);
        sm4sh_energy_enable(e, S4_KE_MOTION, false);
        x->en[S4_KE_CONTROL].speed[0] = x->en[S4_KE_MOTION].speed[0] = x->en[S4_KE_MOTION].speed[1] = 0.0F;
        sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, col(w, e, 4));
        sm4sh_gravity_accel(e, g * col(w, e, 4));
        sm4sh_energy_reset(w, e, S4_KE_STOP, 0, vx, 0.0F);
        x->en[S4_KE_STOP].brake[0] = sm4sh_fp(w, e, SM4SH_FP_AIR_FRICTION);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_STOP, true);
    } else if (type == 0x73) {
        f32 vx = x->en[S4_KE_CONTROL].speed[0] + x->en[S4_KE_STOP].speed[0];
        if (e->situation == SM_GROUND) sm4sh_set_situation(w, e, SM_AIR);
        for (int i = 0; i < S4_KE_COUNT; i++)
            if (i == S4_KE_MOTION || i == S4_KE_STOP) {
                sm4sh_energy_enable(e, i, false);
                x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
            }
        sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, col(w, e, 5));
        sm4sh_gravity_accel(e, 0.0F);
        sm4sh_energy_reset(w, e, S4_KE_CONTROL, -1, vx, 0.0F);
        Sm4shEnergy *ce = &x->en[S4_KE_CONTROL];
        ce->mul_x *= col(w, e, 6);
        ce->add_x *= col(w, e, 6);
        ce->stable[0] = sm4sh_fp(w, e, SM4SH_FP_AIR_SPEED) * col(w, e, 7);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
    } else if (type == 0x74) {
        Sm4shEnergy *ge = &x->en[S4_KE_GRAVITY];
        ge->accel[1] = -g * col(w, e, 7);
        ge->stable[1] = sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED) * col(w, e, 7);
        ge->brake[1] = sm4sh_fp(w, e, SM4SH_FP_AIR_BRAKE_Y) * col(w, e, 7);   // (a fall faster than that slows by 0.012 a tick: hi_attack 475 .. after the hammer)
        sm4sh_energy_enable(e, S4_KE_MOTION, false);
        x->en[S4_KE_CONTROL].brake[0] = sm4sh_fp(w, e, SM4SH_FP_AIR_FRICTION) * col(w, e, 7);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
    }
}

// Villager's Balloon Trip (claim sm4sh.murabito.balloon-trip): its kinetic types move him in the control energy alone (the probe's mask 244), by the
// game's code on his up special row. 0x65, the flight, starts up at column 3 (2.0, shown for its first tick) and 0x64, the air start, at column 1
// (0.3) of the vertical speed he had; each tick the rise loses column 5 (0.03), within column 9 (1.2) up and column 11 (1.2) down. Across, the
// speed steps by column 13 (0.01): forward from rest, back toward rest when moving, so it flickers 0.01 / 0 with the stick let go; in the flight's
// second status (0x15F) the stick adds column 15 (0.028) of its tilt a tick while under column 7 (1.1) (sp_murabito_hi_ground 387 .., hi_air
// 395 .. 488: 1.2 falling 0.03, 0.038 then 0.018 a tick to 1.128). The flaps of a later B press are not recorded (sm4sh.murabito.hi-balloons).
// Luigi's Green Missile (S4P-G1, playtest 2026-12-20: it had no speed; claim sm4sh.luigi.missile-flight). The flight (0x158) runs kinetic type 0x32
// (UNIQ): the game's code, not its MSC, moves him. At frame 3 he leaves the ground at his side special row's columns 10 .. 11 ahead (1.4 .. 2.5) and
// 12 .. 13 up (0.4 .. 0.8) by the charge, F / column 2 (90) with F its status float 6 (the start's 21 frames, column 6, and the charge's); the speeds show
// on that tick and move him from the next. Up to frame 24 the rise loses column 14 (0.01) a tick; from 25 column 17 (0.1) with the fall at most
// column 15 (1.2), and the ahead speed loses column 16 (0.05) a tick, on through the landing (0x15A) to 0 (sp_luigi_s_tap 317 .. 374: 1.6567,
// 0.4933; sp_luigi_s_charge 340 .. 402, 23 frames of charge: 1.9378, 0.5956). The misfire (his flag 0x2100000F, set by the start's draw against
// column 18's 10 %, motion 0x229) leaves at columns 19 (2.5) ahead and 20 (0.8) up whatever the charge and then moves as the flight does
// (sp_luigi_s_misfire 2120 .. 2166; claim sm4sh.luigi.misfire).
static void luigi_missile(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const s32 r = rel(w, e);
    Sm4shEnergy *g = &x->en[S4_KE_GRAVITY], *st = &x->en[S4_KE_STOP];
    if (r == 6 && x->status_frame == 3) {
        const f32 full = col(w, e, 2), f0 = sm4sh_work_float(w, e, 0x01000006u), f = f0 > full ? full : f0, k = full > 0.0F ? f / full : 0.0F;
        const bool misfire = sm4sh_work_flag(w, e, 0x2100000Fu);
        const f32 vx = (misfire ? col(w, e, 19) : col(w, e, 10) + (col(w, e, 11) - col(w, e, 10)) * k) * (f32)e->posture.facing;
        const f32 vy = misfire ? col(w, e, 20) : col(w, e, 12) + (col(w, e, 13) - col(w, e, 12)) * k;
        sm4sh_set_situation(w, e, SM_AIR);
        x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE;
        x->en_on |= 1u << S4_KE_GRAVITY | 1u << S4_KE_STOP;
        memset(g, 0, sizeof *g), memset(st, 0, sizeof *st);
        g->limit[0] = g->limit[1] = st->limit[0] = st->limit[1] = -1.0F;
        g->speed[1] = vy, st->speed[0] = vx;
        g->lr = st->lr = (f32)e->posture.facing;
        e->posture.pos.x -= vx, e->posture.pos.y -= vy;   // (shown on this tick, moving him from the next)
        x->air_frames = -1;   // (the air is the game's code's after the tick's count: 0 on this record, 1 on the next, sp_luigi_s_tap 320 / 321)
        return;
    }
    if (r == 6 && x->status_frame > 3) {
        const bool late = x->status_frame >= 25;
        f32 vy = g->speed[1] - col(w, e, late ? 17 : 14), lim = col(w, e, 15);
        g->speed[1] = vy < -lim ? -lim : vy;
    }
    if (r == 8 && x->kinetic_type == 0x68) {   // (the air end: the fall by his gravity to his fall speed, sm4sh_kinetic.c)
        const f32 vy = g->speed[1] - sm4sh_fp(w, e, SM4SH_FP_GRAVITY), lim = sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED);
        g->speed[1] = vy < -lim ? -lim : vy;
    }
    if ((r == 6 && x->status_frame >= 25) || r == 8) {   // (the ahead speed's loss, on through the landing)
        f32 vx = st->speed[0], d = col(w, e, 16);
        st->speed[0] = vx > d ? vx - d : vx < -d ? vx + d : 0.0F;
    }
}

void sm4sh_msc_s4x_kinetics(World *w, Entity *e)
{
    // Corrin's Dragon Lunge leap (kinetic type 0x65, bound above): the stop energy at the S row's column 6 (0.65) forward from the leap's second tick,
    // when the stick is still forward on that tick; let go by then, the leap goes straight up and stays so (sp_kamui_s_stick / _pin: the B and the
    // stick for one tick, 384, energy 3 0 through the leap; sp_kamui_s_leap / _stab: two ticks, 0.65 from 381 though the stick is back at 382).
    // Tier 4: the stick's least push forward is not measured (sm4sh.kamui.lunge-leap)
    if (who(w, e) == X_KAMUI) {
        Sm4shExt *x = sm4sh_ext(e);
        if (x->kinetic_type == 0x65 && x->status == sm4sh_char(w, e)->msc_first + 1 && x->status_frame >= 1) {
            if (x->status_frame == 1)
                x->mw.lunge_x = x->pad.stick[0] * (f32)e->posture.facing > 0.0F ? sm4sh_work_float(w, e, 0x08000006u) * (f32)e->posture.facing : 0.0F;
            x->en[S4_KE_STOP].speed[0] = x->mw.lunge_x;
            sm4sh_energy_enable(e, S4_KE_STOP, true);
        }
        return;
    }
    if (who(w, e) == X_ROSETTA) {   // Launch Star, one tick of each of its types (rosetta_launch_kinetic)
        Sm4shExt *x = sm4sh_ext(e);
        const s32 r = rel(w, e);
        if (r == 2 && x->kinetic_type == 0x67 && x->status_frame >= 1) {
            sm4sh_gravity_accel(e, col(w, e, 1));
            x->en[S4_KE_GRAVITY].stable[1] = sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED);
        } else if (r == 8 && x->kinetic_type == 0x68 && x->status_frame >= 1) {
            rosetta_launch_step(w, e);
        } else if (r == 9 && x->kinetic_type == 0x69 && x->status_frame >= 1) {
                Sm4shEnergy *st = &x->en[S4_KE_STOP];
                const f32 d = col(w, e, 14), v = st->speed[0];
                st->speed[0] = v > d ? v - d : v < -d ? v + d : 0.0F;
                st->speed[1] -= sm4sh_work_float(w, e, 0x01000008u);   // (float 8: her gravity x column 13, the start's MSC's, script_2283)
        }
        return;
    }
    if (who(w, e) == X_LUIGI && (sm4sh_ext(e)->kinetic_type == S4KT_UNIQ || sm4sh_ext(e)->kinetic_type == 0x67 || sm4sh_ext(e)->kinetic_type == 0x68)) luigi_missile(w, e);
    if (who(w, e) != X_MURABITO) return;
    Sm4shExt *x = sm4sh_ext(e);
    Sm4shEnergy *ce = &x->en[S4_KE_CONTROL];
    if (ce->reset != S4_ENERGY_OWN || !((x->en_on >> S4_KE_CONTROL) & 1)) return;
    if (!sm4sh_msc_status(w, e, x->status)) {   // (left the special: the common statuses' control again)
        ce->reset = 0;
        return;
    }
    f32 vy = ce->speed[1] - col(w, e, 5), up = col(w, e, 9), dn = col(w, e, 11);
    ce->speed[1] = vy > up ? up : vy < -dn ? -dn : vy;
    f32 vx = ce->speed[0], step = col(w, e, 13), sx = rel(w, e) == 0xD || (rel(w, e) == 2 && x->status_frame >= 20) ? x->pad.stick[0] : 0.0F;   // (from the tick the start's 20 frames are over: hi_air 415)
    // the speed that moves him is last tick's plus the step, within column 7 (1.1); the stick's part is added to what the energy shows but moves him
    // only from the next tick (hi_air 429: shown 0.290, moved 0.262 = 0.272 - 0.01; at the cap shown 1.128, moved 1.1)
    f32 cap = col(w, e, 7), base = vx == 0.0F ? step * (f32)e->posture.facing : vx > 0.0F ? -step : step, vb = vx + base, sp = sx * col(w, e, 15);
    vb = vb > cap ? cap : vb < -cap ? -cap : vb;
    ce->speed[0] = vb + sp;
    e->posture.pos.x -= sp;   // (the kinetics add the whole shown speed: take the stick's part back)
}

// --- Robin's Levin Sword and the tomes he drops (his lines of the common statuses; claim sm4sh.reflet.levin-sword) ---------------------------
// The sim runs the common statuses in C, so the lines Robin's file adds to them run here. Instance flag 0x7A is the Levin Sword in his hand
// (his smash attacks' and aerials' game scripts pick its boxes with IS_FLAG 0x2000007A), int 0x8C its uses (8), int 0x91 the tomes and the sword
// to drop (bits by kind: 0 .. 6 the tomes, 7 the sword).
static const u32 kLevinFlag = 0x2000007Au, kLevinUses = 0x1000008Cu, kDropQueue = 0x10000091u, kLevinTimer = 0x1000008Du;

// Wario Waft's charge (claim sm4sh.wario.waft-charge): his down special's MSC picks the weak, partly charged, charged or full Waft by instance int
// 0x10000086 (wario.mscsb script_2279: >= 1, 2, 3) and nothing in the MSC writes it: the game's own code does, as Brawl's ftWarioCommon::processUpdate
// does (brawl_ft_wario.c wa_update). Frames count while he is not in a stop nor in the Waft (0x155 or its flight 0x16F), kept through a KO, up to his
// down special row's column 0 seconds (110); the level is 1 from column 1 seconds (15), 2 from column 2 (55) and 3 at the top. A Waft starts the count
// over; the level it read holds until it ends. The engine keeps the frames in its own int 0x10FF0086 (no MSC id).
static const u32 kWaftLevel = 0x10000086u, kWaftCount = 0x10FF0086u;
static f32 waft_col(World *w, Entity *e, u32 k)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (ch->msc_param_group < 0) return 0.0F;
    u32 g = (u32)ch->msc_param_group + 3u;
    if (g >= ch->nvl || ch->vl[g].per <= k) return 0.0F;
    u32 row = sm4sh_cext(e)->mw.variant < (u32)ch->vl[g].count ? sm4sh_cext(e)->mw.variant : 0u;
    return sm4sh_vl(w, e, ch, g, row * ch->vl[g].per + k);
}

static void waft_charge(World *w, Entity *e)
{
    s32 r = rel(w, e);
    if (r == 3 || r == 0x1D) {
        sm4sh_work_int_set(w, e, kWaftCount, 0);
        return;
    }
    if (sm4sh_cext(e)->stopped) return;
    s32 top = (s32)(waft_col(w, e, 0) * 60.0F), c = sm4sh_work_int(w, e, kWaftCount) + 1;
    if (top <= 0) return;
    if (c > top) c = top;
    sm4sh_work_int_set(w, e, kWaftCount, c);
    s32 lv = c >= top ? 3 : c >= (s32)(waft_col(w, e, 2) * 60.0F) ? 2 : c >= (s32)(waft_col(w, e, 1) * 60.0F) ? 1 : 0;
    if (sm4sh_work_int(w, e, kWaftLevel) != lv) sm4sh_work_int_set(w, e, kWaftLevel, lv);
}

// Robin's books and the Levin Sword come back after a time (the game's code, FighterSpecializer_Reflet's frame function; claim sm4sh.reflet.recharge):
// each has its uses (Arcfire's in instance float 0x2F) and a timer int, both set from his vl group 15 when he is made (the entries the MSC's 0x14
// parameters index: 0x14000000 + n is the group's flat value 48 + n). Every frame, after the status's main, a spent one (uses 0 or less) counts
// its timer down; on the frame after it reads 0 its uses come back, the timer is set again and its kind's bit goes into int 0x93, which sends
// Robin from Wait to the revival status (0x16D the sword, 0x16E a book; his own file runs them). sp_reflet_recharge: Arcfire spent at 880 (timer
// 719 that frame), back at 1600; Nosferatu 1270 -> 3670; the sword 1960 -> 2560 (0x16D at once, Robin in Wait), the book's 0x16E at 1636 when
// the up smash ends into Wait. The thunder and Elwind books are not spent in a recording: the same rule with their own numbers.
// The frame's count (after the status's main). Returns the revival status Robin goes to from Wait, or -1.
// Wario leaving his bike (0x16B, SpecialSEscape: its frame 10 sets status flag 0x2100000E; until then the bike carries him, sm4sh_art_vet.c
// bike_jumper): he springs off, 1.62 back and 9.15 up from the bike's place on that tick, with 1.502 forward in the stop energy (braked by the
// air friction) and 2.799 up in the gravity energy, moving by them from the next (s4a_wario_bike_off 435: 25.4, 0.01 -> 23.78, 9.16 as the bike
// drives on at 2.29; 436: 1.462 / 2.707). The numbers are the recording's alone: no row column gives them, and the game's
// code that sets them (the unbound sys 0x2a 0x2713 in 0x16A's main, a model link) is not read; one recording, at one bike speed. The engine's
// int 0x10FF0040 marks the jump made.
static const u32 kBikeLeft = 0x10FF0040u;
static void wario_bike_leave(World *w, Entity *e)
{
    s32 r = rel(w, e);
    if (r != 0x18 && r != 0x19) {
        if (sm4sh_work_int(w, e, kBikeLeft)) sm4sh_work_int_set(w, e, kBikeLeft, 0);
        return;
    }
    if (r != 0x19 || sm4sh_work_int(w, e, kBikeLeft) || !sm4sh_work_flag(w, e, 0x2100000Eu)) return;
    sm4sh_work_int_set(w, e, kBikeLeft, 1);
    f32 f = (f32)e->posture.facing;
    e->posture.pos.x += -1.62F * f;
    e->posture.pos.y += 9.15F;
    if (e->situation == SM_GROUND) sm4sh_set_situation(w, e, SM_AIR);
    sm4sh_energy_reset(w, e, S4_KE_STOP, 6, 1.502F * f, 0.0F);
    sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, 2.799F);
    sm4sh_energy_enable(e, S4_KE_STOP, true);
    sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
}

// The bike's turn (claim sm4sh.wario.bike-turn, Tier 4: sp_wario_s_turn): in the drive (0x164) the stick pushed back starts it, the game's code with
// no MSC request (430: `18: 9 -> 167` with the stick at -1 against his facing 1; the threshold, 0.5, is the bike's own param 0x200001C, a guess
// for Wario's); the start, loop and end (0x167 .. 0x169) put the bike in its own (5 .. 7) as they begin (430, 442, 465), as the drive puts it in 2.
static void wario_bike_turn(World *w, Entity *e)
{
    const s32 r = rel(w, e);
    // (out of the wheelie with the bike: its end over, the bike back in its drive, he in his, the same tick: sp_wario_s_wheelie 492)
    if (r == 0x13 && !sm4sh_cext(e)->stopped && sm4sh_art_status_of(w, e, 0) == 2) {
        sm4sh_change_status(w, e, sm4sh_char(w, e)->msc_first + 0x12);
        return;
    }
    if (r >= 0x15 && r <= 0x17 && !sm4sh_cext(e)->stopped) {   // (he follows the bike's loop, end and drive: 442, 465, 486, the same ticks)
        const s32 b = sm4sh_art_status_of(w, e, 0), to = b == 6 ? 0x16 : b == 7 ? 0x17 : b == 2 ? 0x12 : -1;
        if (to >= 0 && to != r) sm4sh_change_status(w, e, sm4sh_char(w, e)->msc_first + to);
        return;
    }
    if (r != 0x12 || sm4sh_cext(e)->stopped) return;
    const Sm4shExt *x = sm4sh_cext(e);
    if (x->pad.stick[0] * (f32)e->posture.facing > -0.5F || !sm4sh_art_alive(w, e, 0)) return;
    sm4sh_change_status(w, e, sm4sh_char(w, e)->msc_first + 0x15);
}

// The bike's wheelie (claim sm4sh.wario.bike-wheelie): in the drive (0x164) the stick up starts it, the game's code with no MSC request, after both
// mains: the bike to its status 3, then Wario to 0x165, whose main runs at once (sp_wario_s_wheelie 413: `18: 9 -> 3` on the bike, `18: 9 -> 165`,
// then his main's change_motion 0x279, SpecialSWheelieStart, frame 0 that tick). His 0x165 and the bike's 3 are their own MSC from there (the
// start, the loop, the end on the stick let go, back to the drive). The threshold: 0.3 does not start it (410 .. 412), 0.6 does (413); taken as
// 0.5, the turn's (the bike's param 0x200001C). Returns his new status, or -1.
static s32 wario_bike_wheelie(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    if (rel(w, e) != 0x12 || x->stopped || x->pad.stick[1] < 0.5F || !sm4sh_art_alive(w, e, 0)) return -1;
    if (!sm4sh_art_status_only(w, e, 0, 3)) return -1;
    for (s32 i = 0; i < w->nentities; i++) {   // (the change sets its speed to its column 41, 2, read that tick: 413)
        Entity *b = &w->entities[i];
        if (!sm4sh_is_weapon(b) || sm4sh_cwext(b)->removed || world_entity(w, b->art.spawner) != e) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, b);
        if (!d || d->art != S4ART_WBIKE) continue;
        Sm4shWeaponExt *bx = sm4sh_wext(b);
        bx->speed[0] = sm4sh_art_param(w, b, 41) * (f32)bx->lr, bx->speed[1] = 0.0F;
    }
    return sm4sh_char(w, e)->msc_first + 0x13;
}

static void absorb_heal_tick(World *w, Entity *e)
{
    if (sm4sh_cext(e)->stopped) return;
    for (u32 k = 0; k < AB_HEAL_SLOTS; k++) {
        s32 t = sm4sh_work_int(w, e, kHealWait + k);
        if (t <= 0) continue;
        sm4sh_work_int_set(w, e, kHealWait + k, --t);
        if (t > 0) continue;
        f32 heal = (f32)sm4sh_work_int(w, e, kHealAmount + k) / 1000.0F;
        e->fighter.percent = e->fighter.percent > heal ? e->fighter.percent - heal : 0.0F;
        // (the heal's tone, the game code's common snd_se_common_LifeUp, at 0 % as well: sp_ness_lw_laser 344, sp_lucas_lw_laser 342, the
        // absorb + 15; claim sm4sh.pk.magnet-sounds)
        sm4sh_sound_play(w, e, AB_LIFEUP_SE, 0, 0);
        // (and its sparkle, the common 0x35, follow on joint 0 at size 0.8, flag 0: the same ticks, the slot 53 ticks; claim sm4sh.pk.magnet-fx)
        u32 ev[12] = { 0 };
        const f32 sz = AB_LIFEUP_FX_SIZE;
        ev[0] = S4CODE_FOLLOW, ev[1] = AB_LIFEUP_FX, ev[2] = 0;
        memcpy(&ev[9], &sz, 4);
        ev[11] = sm4sh_code_fx_handle((u32)w->tick, entity_index(w, e));
        sim_emit(w, e, S4_EV_CODE_FX, ev, 12);
    }
}

// PSI Magnet's hum, Special_L01, is the game code's too (no script or MSC call plays it): once, as the hold (0x15F) follows the start; the hold
// the absorb goes back to plays none (sp_ness_lw_laser 309 / 345, sp_lucas_lw_laser 309 / 346). Without it the magnet was silent but for the
// absorb's L02, the 2026-12-28 playtest's "no sound" (claim sm4sh.pk.magnet-sounds)
static void magnet_hum(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    const s32 first = sm4sh_char(w, e)->msc_first;
    if (x->status_frame != 0 || x->status != first + 0xD || x->prev_status != first + 3) return;
    sm4sh_sound_play(w, e, who(w, e) == X_NESS ? AB_NESS_HUM_SE : AB_LUCAS_HUM_SE, 0, 0);
}

// Charizard's tail flame: his game code asks PtcLizardonTailFire (0x03210000, his effect entry 0, a looping emitter) once at the match's start,
// following joint 1021 (the tail's end) at size 1; no script asks it (sp_lizardon_s_hit's effect log, tick 3: `follow 03210000 joint 1021 size 1`).
// Without it he showed no flame, the 2026-12-28 playtest's "no tail flame" (claim sm4sh.lizardon.tail-flame)
#define LZ_TAIL_FX 0x03210000u
#define LZ_TAIL_JOINT 1021
static void lizardon_tail(World *w, Entity *e)
{
    u32 ev[12] = { 0 };
    const f32 one = 1.0F;
    ev[0] = S4CODE_FOLLOW, ev[1] = LZ_TAIL_FX, ev[2] = (u32)LZ_TAIL_JOINT;
    memcpy(&ev[9], &one, 4);
    ev[11] = sm4sh_code_fx_handle((u32)w->tick, entity_index(w, e));
    sim_emit(w, e, S4_EV_CODE_FX, ev, 12);
}

s32 sm4sh_msc_s4x_tick(World *w, Entity *e)
{
    if (who(w, e) == X_LIZARDON && w->tick == 3) lizardon_tail(w, e);
    if (who(w, e) == X_KOOPA && sm4sh_cext(e)->status != KOOPA_BREATH) koopa_fuel_step(w, e, 0, false), koopa_fuel_step(w, e, 1, false);
    if (who(w, e) == X_WARIO) {
        waft_charge(w, e), wario_bike_leave(w, e), wario_bike_turn(w, e);
        const s32 wv = wario_bike_wheelie(w, e);
        if (wv >= 0) return wv;
    }
    if (who(w, e) == X_NESS || who(w, e) == X_LUCAS || mii_vortex(w, e)) absorb_heal_tick(w, e);
    if (who(w, e) == X_NESS || who(w, e) == X_LUCAS) magnet_hum(w, e);
    if (sm4sh_msc_s4p_fighter(w, e)) return sm4sh_msc_s4p_tick(w, e);
    if (who(w, e) != X_ROBIN) return -1;
    for (u32 i = 0; i < RB_N; i++) {
        f32 *af = kBooks[i].uses ? NULL : arcfire_uses(e);
        if (!kBooks[i].uses && !af) continue;
        f32 left = kBooks[i].uses ? (f32)sm4sh_work_int(w, e, kBooks[i].uses) : *af;
        if (left > 0.0F) continue;
        s32 t = sm4sh_work_int(w, e, kBooks[i].timer);
        if (t > 0) {
            sm4sh_work_int_set(w, e, kBooks[i].timer, t - 1);
            continue;
        }
        f32 mx = robin_p14(w, e, kBooks[i].max);
        if (af) *af = mx;
        else sm4sh_work_int_set(w, e, kBooks[i].uses, (s32)mx);
        sm4sh_work_int_set(w, e, kBooks[i].timer, (s32)robin_p14(w, e, kBooks[i].again));
        sm4sh_work_int_set(w, e, kRevive, (s32)((u32)sm4sh_work_int(w, e, kRevive) | 1u << kBooks[i].kind));
    }
    // The Levin Sword's int 0x8D (480 at each use, which his MSC sets) counts down while the sword has uses, to -1 (sp_reflet_recharge's raw dump;
    // claim sm4sh.reflet.levin-timer: nothing recorded reads it)
    if (sm4sh_work_int(w, e, kLevinUses) > 0) {
        s32 lt = sm4sh_work_int(w, e, kLevinTimer);
        if (lt > -1) sm4sh_work_int_set(w, e, kLevinTimer, lt - 1);
    }
    // (in Wait, after its main: the sword's revival first; entered from Wait, which is its previous status, sp_reflet_recharge 1636)
    s32 q = sm4sh_work_int(w, e, kRevive);
    return sm4sh_cext(e)->status == S4ST_WAIT && q != 0 ? ((q & 0x80) ? 0x16D : 0x16E) : -1;
}

// script_2247 then 2248 (a smash's start, a smash-input aerial): out if it has uses, and a use taken while it is out; the last one queues the sword.
// With none left, the try takes the 0x14000003 parameter (20 frames) off the sword's timer (sp_reflet_sword_empty 1020: 520 -> 500, 1100: 420 -> 400).
static void levin_take(World *w, Entity *e, bool draw)
{
    if (draw && sm4sh_work_int(w, e, kLevinUses) <= 0)
        sm4sh_work_int_set(w, e, kBooks[RB_SWORD].timer, sm4sh_work_int(w, e, kBooks[RB_SWORD].timer) - (s32)robin_p14(w, e, 3));
    if (draw && sm4sh_work_int(w, e, kLevinUses) > 0) sm4sh_work_flag_set(w, e, kLevinFlag, true);
    if (!sm4sh_work_flag(w, e, kLevinFlag)) return;
    s32 u = sm4sh_work_int(w, e, kLevinUses) - 1;
    sm4sh_work_int_set(w, e, kLevinUses, u);
    if (u <= 0) sm4sh_work_int_set(w, e, kDropQueue, sm4sh_work_int(w, e, kDropQueue) | 0x80);
}

// The status change for Robin: Wait's pre goes to the throw-away status 0x8C while a tome or the sword is queued (script_2263 -> 2254;
// sp_reflet_lw_empty 713, sword_empty 1016), which his own file runs (Sm4shChar.msc_own_*).
s32 sm4sh_msc_s4x_redirect(World *w, Entity *e, s32 status)
{
    if (who(w, e) != X_ROBIN) return status;
    if (status == S4ST_WAIT && sm4sh_work_int(w, e, kDropQueue) != 0) {
        u32 q = (u32)sm4sh_work_int(w, e, kDropQueue);
        s32 bit = 0;
        while (bit < 31 && !(q >> bit & 1)) bit++;
        if (sm4sh_cext(e)->status != 0x8C) sm4sh_artr_discard(w, e, bit);   // the spent one into his hand (sm4sh_art_robin.c)
        return 0x8C;
    }
    return status;
}

// After a common status's set-up (its motion chosen): the Levin Sword's lines. A smash's start draws it and takes a use (script_2249), its end puts
// it away once the uses are gone (script_2251; a smash's continuation keeps it); the jab, the dash attack, the tilts and a few others put it away
// (script_2250); an aerial (script_2252): the neutral one puts it away, the others draw it when the stick was flicked fewer than 5 frames before
// (ControlModule 4 / 5, the x and y flicks) and take a use while it is out (sp_reflet_sword_empty: eight Levin up smashes of 15 and 10, then the
// bronze sword's 9 from the ninth).
void sm4sh_msc_s4x_common(World *w, Entity *e, s32 old, s32 status)
{
    // Wario's fall out of the Corkscrew (0x16E -> FallSpecial): his up special row's column 6 (-0.9) down and column 5 (0.15) forward in the control
    // energy, braking by the air (sp_wario_hi_ground 436: -0.9, 0.15, then 0.11 ..; the game's code)
    if (who(w, e) == X_WARIO && status == S4ST_FALL_SPECIAL && old == sm4sh_char(w, e)->msc_first + 0x1C) {
        Sm4shExt *xw = sm4sh_ext(e);
        xw->en[S4_KE_GRAVITY].speed[1] = col(w, e, 6);
        xw->en[S4_KE_CONTROL].speed[0] = col(w, e, 5) * (f32)e->posture.facing;
        return;
    }
    // Villager's up and down air (motions 0x6B / 0x6C) carry one, two or three turnips, which their game scripts read in status int 0x11000004:
    // his line of the aerial (murabito.mscsb script_2261) sets it from a random float against the weights of params 0x4000000 .. 2 (30 / 30 / 40),
    // 3 while his instance flag 0x2000007B is up (sp_murabito_tools 481: `a: 6 -> 0.4923`, two turnips, the up air's 10 % box; claim
    // sm4sh.murabito.uair-turnips)
    if (who(w, e) == X_MURABITO && status == S4ST_ATTACK_AIR && (sm4sh_ext(e)->motion == 0x6B || sm4sh_ext(e)->motion == 0x6C)) {
        s32 k = 3;
        if (!sm4sh_work_flag(w, e, 0x2000007Bu)) {
            // (the weights as the systrace reads them, `17: 0 4000000 -> 30.0` .. `4000002 -> 40.0`: where the 0x04 parameter kind lives in his
            // files is not found, so they are the recorded values)
            const f32 w0 = 30.0F, w1 = 30.0F, w2 = 40.0F, sum = w0 + w1 + w2;
            const f32 r = (f32)rng_gameplay(w, entity_index(w, e), "msc_randf", 1u << 24) * (1.0F / 16777216.0F);
            k = r < w0 / sum ? 1 : r < w0 / sum + w1 / sum ? 2 : 3;
        }
        sm4sh_work_int_set(w, e, 0x11000004u, k);
        return;
    }
    if (who(w, e) != X_ROBIN) return;
    Sm4shExt *x = sm4sh_ext(e);
    bool smash_old = old >= S4ST_ATTACK_S4_START && old <= S4ST_ATTACK_HI4;
    bool cont = smash_old && status > old && (old - S4ST_ATTACK_S4_START) / 3 == (status - S4ST_ATTACK_S4_START) / 3 && status <= S4ST_ATTACK_HI4;
    if ((smash_old && !cont) || old == S4ST_ATTACK_AIR)
        if (sm4sh_work_int(w, e, kLevinUses) <= 0) sm4sh_work_flag_set(w, e, kLevinFlag, false);
    if (status == S4ST_ATTACK_S4_START || status == S4ST_ATTACK_LW4_START || status == S4ST_ATTACK_HI4_START) levin_take(w, e, true);
    if (status == S4ST_ATTACK || (status >= 0x27 && status <= 0x2A) || status == 0x75 || status == 0x56 || status == 0x87)
        sm4sh_work_flag_set(w, e, kLevinFlag, false);
    if (status == S4ST_ATTACK_AIR) {
        s32 m = x->motion;
        if (m == 0x68) sm4sh_work_flag_set(w, e, kLevinFlag, false);
        else {
            u32 fl = m == 0x69 || m == 0x6A ? x->pad.flick[0] : x->pad.flick[1];
            levin_take(w, e, fl < 5);
        }
    }
}

// --- the absorbers: Ness's and Lucas's PSI Magnet, Mr. Game & Watch's Oil Panic (claims sm4sh.absorb.*) ----------------------------------------
// The game's absorber is a shield of the fighter's own code: the MSC only turns it on and off (Ness / Lucas: their own native 0x3EC (0, on), in the
// down special's start 0x155 and its end callback, gamewatch.mscsb has no call: the bucket's game script raises status flag 0x2100000F at frame 5
// and the main of 0x159 / 0x15A reads it). An energy weapon's absorbable hitbox that meets it is gone (sm4sh_weapon.c sm4sh_weapon_detect_reflect)
// and the fighter takes it in its resolve (sm4sh_msc_s4x_absorbed).
// The sphere: the down special row's columns (Ness's 18 4 8 .. 1.6 30 1 0 6.5 0 14, Lucas's .. 2.5 30 1 0 6.5 11.5 12.8): column 10 up, column 11
// forward, column 12 the radius, column 7 the strongest hitbox it takes; column 6 the heal (the damage times it). Mr. Game & Watch's bucket:
// fitted to s4a_gw_oil (AB_GW_*).
#define AB_GW_FWD 6.0F
#define AB_GW_UP 9.0F
#define AB_GW_RADIUS 9.0F
// The Mii Gunner's Absorbing Vortex (his down special's third variant) is PSI Magnet's code: its row (vl group 15 row 2, the rows 23 apart) holds
// Ness's columns 7 on (column 17 up, 18 forward, 19 the radius, 14 the strongest hitbox, 13 the heal; the air float's 0.8 / 0.8 / 0.03 where Ness's
// 0.5 / 0.5 / 0.0267 stand); his absorber stands through the vortex 0x16B and the absorb 0x16C, which it goes to (mii_g_lw3_laser 412: Fox's laser
// taken 9.7 from the sphere's centre, 14 its radius; the laser drawn in, Fox's 0 %). Claim sm4sh.mii.absorbing-vortex.
static bool mii_vortex(const World *w, const Entity *e)
{
    return w && e && e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_SM4SH && !strcmp(sm4sh_char(w, e)->base.name, "miigunner") &&
           sm4sh_cext(e)->mw.special == 3 && sm4sh_cext(e)->mw.variant == 2;
}
static bool absorber_fighter(int f) { return f == X_NESS || f == X_LUCAS || f == X_GAMEWATCH; }

static void absorber_set(World *w, Entity *e, bool on)
{
    Reflector *r = &e->hit.reflect;
    int f = who(w, e);
    if (!on) {
        if (r->mode == SM_RFL_ABSORB) memset(r, 0, sizeof *r);
        return;
    }
    memset(r, 0, sizeof *r);
    r->mode = SM_RFL_ABSORB;
    r->bone = -1;
    f32 lr = (f32)e->posture.facing, size = sm4sh_fp(w, e, SM4SH_FP_SIZE);
    if (f == X_GAMEWATCH) {
        r->offset = v3(AB_GW_FWD * lr, AB_GW_UP, 0.0F);
        r->radius = AB_GW_RADIUS * size;
    } else {
        const u32 o = mii_vortex(w, e) ? 7u : 0u;
        r->offset = v3(col(w, e, o + 11) * lr, col(w, e, o + 10), 0.0F);
        r->radius = col(w, e, o + 12) * size;
        r->max_damage = (s32)col(w, e, o + 7);
        r->dmg_mul = col(w, e, o + 6);
    }
    r->pos = v3_add(e->posture.pos, r->offset);
}

// Whether a status change keeps the absorber: the down special's statuses that carry it (Ness / Lucas: the start, the hold and the absorb, 0x155 /
// 0x15F / 0x160; the end 0x161 takes hits, though its MSC end callback only turns the absorber off on the way to a status outside 0x15F .. 0x161:
// s4a_lucas_magnet 479 / 489, two lasers hit Lucas in 0x161; Mr. Game & Watch: the bucket and its catch, 0x159 / 0x15A).
bool sm4sh_msc_s4x_absorber_keeps(const World *w, const Entity *e, s32 status)
{
    int f = who(w, e);
    s32 r = status - sm4sh_char(w, e)->msc_first;
    if (mii_vortex(w, e)) return e->hit.reflect.mode == SM_RFL_ABSORB && (r == 0x19 || r == 0x1A);
    if (!absorber_fighter(f) || e->hit.reflect.mode != SM_RFL_ABSORB) return false;
    return f == X_GAMEWATCH ? (r == 7 || r == 8) : (r == 3 || r == 0xD || r == 0xE);
}

// Mr. Game & Watch's bucket takes what it meets while its game script's flag 0x2100000F stands, in 0x159 and the catch 0x15A (the flag kept by the
// catch's init_settings mask 0xFFFFE000)
static void gw_bucket(World *w, Entity *e)
{
    s32 r = rel(w, e);
    // the Parachute (up special's open, 0x157, in the air): the fall stops accelerating and holds -0.62 a tick (a gravity energy at that speed, no
    // acceleration) from the tick after it opens, the horizontal speed the rise had going on in the stop energy and braking by his air friction
    // (0.012 a tick: sp_gamewatch_r2 500 .. 531, 0.3655 -> 0; Cemu trace, the game's code sets it: no param holds 0.62; tier 4, claim
    // sm4sh.gamewatch.parachute-fall)
    if (r == 5 && e->situation != SM_GROUND && sm4sh_ext(e)->status_frame == 0) {
        Sm4shExt *x = sm4sh_ext(e);
        air_stop_carry(w, e);
        sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, -0.62F);
        sm4sh_gravity_accel(e, 0.0F);
        x->en[S4_KE_GRAVITY].stable[1] = 0.62F;
    }
    // the spill (0x15B): its boxes deal what the units stored, at least column 4 (18) (SSBWiki's Brawl numbers, which Smash 4's row repeats: 2.8, 18,
    // 20 a unit), in place of the script's 3.36 / 4.8 / 8.16 (s4a_gw_oil 534: three of Fox's close lasers, 3 x 3.15 x 2.8 = 26.46, dealt 27.783 with
    // the spill's staling). Taken from the units on its first tick (the MSC empties 0x2F there).
    if (r == 9) {
        Sm4shExt *x = sm4sh_ext(e);
        if (x->status_frame == 0) {
            f32 tot = 0.0F;
            for (u32 k = 0; k < 3; k++) {
                tot += (f32)sm4sh_work_int(w, e, kOilUnit + k) / 1000.0F;
                sm4sh_work_int_set(w, e, kOilUnit + k, 0);
            }
            if (tot < col(w, e, 4)) tot = col(w, e, 4);
            sm4sh_work_int_set(w, e, kOilTotal, (s32)(tot * 1000.0F + 0.5F));
        }
        f32 d = (f32)sm4sh_work_int(w, e, kOilTotal) / 1000.0F;
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].damage = d;
    }
    bool on = (r == 7 || r == 8) && sm4sh_work_flag(w, e, 0x2100000Fu);
    if (on != (e->hit.reflect.mode == SM_RFL_ABSORB)) absorber_set(w, e, on);
}

// The absorb, in the absorber's resolve (`dmg` the weapon's hitbox damage with its staling, before the weapon's own power: Fox's close laser 3.15):
// - Ness / Lucas: healed by the damage times column 6 (not below 0), and to the absorb status 0x160 (SpecialLwHit / SpecialAirLwHit), whose
//   first main runs at once (as a reflector's reflect status);
// - Mr. Game & Watch: the bucket (instance float 0x2F, 3 at most) fills by one, column 8 (2) from column 7 (10) % and column 10 (3) from column
//   9 (20) % (SSBWiki); each unit stores the damage times column 5 (2.8), the units' share of it, at most column 6 (20) a unit (an overflow's
//   damage goes into the last free unit); status flag 0x21000012 goes up and his main runs at once, which goes to the catch 0x15A (s4a_gw_oil:
//   the lasers absorbed at 416, 426 (a catch again) and 465 are each the catch's first tick, 0x2F reads 2 at 450 and 3 at 489). A full bucket
//   takes the weapon and nothing else (465's catch runs its 24 frames through the fourth laser).
// The units' damage the spill reads is the engine's (ints 0x10FF0010 .. 12, the damage x 1000).
// Returns the status to go to, -2 to run the main, or -1.
s32 sm4sh_msc_s4x_absorbed(World *w, Entity *e, f32 dmg)
{
    int f = who(w, e);
    if (!absorber_fighter(f) && !mii_vortex(w, e)) return -1;
    if (f == X_GAMEWATCH) {
        s32 have = (s32)sm4sh_work_float(w, e, 0x2Fu);
        if (have >= 3) return -1;
        s32 units = dmg >= col(w, e, 9) ? (s32)col(w, e, 10) : dmg >= col(w, e, 7) ? (s32)col(w, e, 8) : 1;
        f32 store = dmg * col(w, e, 5), cap = col(w, e, 6);
        s32 take = units < 3 - have ? units : 3 - have;
        for (s32 k = 0; k < take; k++) {
            f32 v = k == take - 1 ? store * (f32)(units - k) / (f32)units : store / (f32)units;
            if (v > cap) v = cap;
            sm4sh_work_int_set(w, e, kOilUnit + (u32)(have + k), (s32)(v * 1000.0F + 0.5F));
        }
        sm4sh_work_float_set(w, e, 0x2Fu, (f32)(have + take));
        sm4sh_work_flag_set(w, e, 0x21000012u, true);
        return -2;
    }
    // the heal waits while the absorbed weapon is drawn in (s4a_lucas_magnet: caught at 427, Lucas's 2.94 % gone at 442)
    for (u32 k = 0; k < AB_HEAL_SLOTS; k++)
        if (sm4sh_work_int(w, e, kHealWait + k) <= 0) {
            sm4sh_work_int_set(w, e, kHealWait + k, AB_HEAL_DELAY);
            sm4sh_work_int_set(w, e, kHealAmount + k, (s32)(dmg * e->hit.reflect.dmg_mul * 1000.0F + 0.5F));
            break;
        }
    return sm4sh_char(w, e)->msc_first + (mii_vortex(w, e) ? 0x1A : 0xE);
}

// Returns true with *ret set when this file binds the native (before the shared table).
// The veterans' natives (PB-S4-SPECIALS2), tried before the shared table. Each names the recording that showed it.
// Charizard's Flare Blitz (SpecialS: the rush 0x157, its end 0x158, the blown-back status 0x159; claim sm4sh.lizardon.blitz-recoil):
// - DamageModule 0x24 9 (amount): his own damage, 5 % (the S row's column 0) as the rush starts and 1 % every 10 frames (int column 0xB) of the
//   blown-back status, 10 % in all (sp_lizardon_s_hit 402, 411 .. 451; sm4sh_self_damage);
// - 0x24 0xB (3, 15.0): set with the rush and read nowhere the trace shows (no reaction, armour or damage changes on any hit through it): 0;
// - 0x30 1: whether he is in a hit's stop; the rush's main waits it out after its hit (sp_lizardon_s_hit 406 .. 410: 1 through his hitlag,
//   the game's answer), where the shared table reads the victim's stop only.
static bool lizardon_sys(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    switch (SYS(id, n ? a[0] : 0)) {
    case SYS(0x24, 9):
        if (n >= 2) sm4sh_self_damage(c->w, c->e, asf_x(a[1]));
        *ret = 0;
        return true;
    case SYS(0x24, 0xB):
        *ret = 0;
        return true;
    // StatusModule 0x18 0xD: -1 in every call of his recordings, as for the sword fighters (sm4sh_msc_sys_s4l.c); the status change's code
    // reads it (sp_lizardon_s_ground 402, 411, 460)
    case SYS(0x18, 0xD):
        *ret = 0xFFFFFFFFu;
        return true;
    // ControlModule 0xE 0xC: as for the sword fighters and Ryu, 0 in a status its own script changed to (the rush 0x157 out of the start
    // 0x153, sp_lizardon_s_ground 402: the rush's main then takes the branch that reads its flag 0xB and goes on rushing past frame 15;
    // claim sm4sh.msc.changing-flag); StatusModule 0x18 3, the script's change, marks it
    case SYS(0x18, 3):
        sm4sh_ext(c->e)->mw.by_script = 1;
        return false;
    case SYS(0x0E, 0xC): {
        const Sm4shExt *x = sm4sh_cext(c->e);
        *ret = x->mw.changing && !x->mw.script_change;
        return true;
    }
    // MotionModule set_frame (0x2713, frame): the rush's motion starts again from its frame 0 at each pass (its main, script_2273: past half the
    // motion, (29 + 1) / 2 frames, it counts int 0x11000003 and below the S row's column 5 (2) passes sets the motion again and the frame 0:
    // sp_lizardon_s_ground 417, frame 15 -> 0, the rush on to 432; claim sm4sh.lizardon.blitz-rush)
    case SYS(0x12, 0x2713): {
        if (n < 2) return false;
        Sm4shExt *x = sm4sh_ext(c->e);
        sm4sh_change_motion(c->w, c->e, x->motion, asf_x(a[1]), x->rate);
        *ret = 0;
        return true;
    }
    // KineticModule 0xF on the stop energy: the rush's slowing, -0.05 a tick from 4 (the S row's columns 1, 2: sp_lizardon_s_hit 403 .. 405
    // 3.95, 3.9, 3.85), held through the hit's stop
    case SYS(0x10, 0xF):
        if (n < 3 || a[1] != S4_KE_STOP) return false;
        sm4sh_ext(c->e)->mw.stop_accel = asf_x(a[2]);
        *ret = 1;
        return true;
    case SYS(0x30, 1): {
        const Sm4shExt *x = sm4sh_cext(c->e);
        *ret = x->stop_victim > 0 || x->stop_attack > 0;
        return true;
    }
    default:
        return false;
    }
}

// The rush's hit raises its status flag 0xD (the game's code: no native of the status writes it; it is set on the contact's tick,
// sp_lizardon_s_hit 405), which its main reads once the stop is over to go to the blown-back status 0x159 (411), the blast with it
void sm4sh_msc_s4x_inflict(World *w, Entity *e)
{
    if (sm4sh_msc_s4x_blitz_rush(w, e)) sm4sh_work_flag_set(w, e, 0x2100000Du, true);
}

bool sm4sh_msc_s4x_blitz_blown(const World *w, const Entity *e) { return who(w, e) == X_LIZARDON && rel(w, e) == 7; }
s32 sm4sh_msc_s4x_blitz_status(const World *w, const Entity *e, s32 status) { return who(w, e) == X_LIZARDON ? status - sm4sh_char(w, e)->msc_first : -1; }
bool sm4sh_msc_s4x_blitz_rush(const World *w, const Entity *e) { return who(w, e) == X_LIZARDON && rel(w, e) == 5; }

static bool vet_sys(Sm4shMscCtx *c, int f, u32 id, const u32 *a, u32 n, u32 *ret)
{
    (void)a;
    if (f == X_LIZARDON && lizardon_sys(c, id, a, n, ret)) return true;
    // Link's Hero's Bow: each motion change of SpecialN (0x152: the start, the hold at the start's end, the shot) restarts the status counter the trace
    // shows (sp_link_n_full 353 / 380, sp_link_n_tap 317: 0 with the new motion; claim sm4sh.link.bow-counter); the call goes on to the shared table
    if (f == X_LINK && id == 0x12 && n >= 2 && a[0] == 1 && rel(c->w, c->e) == 0) sm4sh_ext(c->e)->status_age = 0;
    // (Kirby's copy of the bow the same, its change being change_motion_kirby_copy 0x2B: sp_kirby_copy_link_b3 547, the shot's motion and the counter 0)
    if (f == X_KIRBY && id == 0x12 && n >= 2 && a[0] == 0x2B && who_copy(c->w, c->e) == X_LINK) sm4sh_ext(c->e)->status_age = 0;
    // Link's bomb (article 7, an item: sm4sh_art_link.c bomb_*): SpecialLw's 0x2727 (7) asks whether one may be pulled (none in his hand), 0x2728 (7, 0)
    // pulls it into his hand (sp_link_lw_pull 316: `20: 2727 7 -> 1`, `20: 2728 7 0 -> 1`, the item from that tick); ItemModule 0x3E 4 whether he holds an
    // item, 0x11 its kind (0x73, the bomb's 115), 5 (8) whether it is one his attack throws (his item throw 0x8C: sp_link_lw_throw_hit 441)
    // (Toon Link's bomb is his article 9: sp_toonlink_lw_pull 316 `20: 2728 9 0 -> 1`)
    const u32 bomb_art = f == X_LINK && !strcmp(sm4sh_char(c->w, c->e)->base.name, "toonlink") ? 9u : 7u;
    if (f == X_LINK && id == 0x20 && n >= 2 && a[1] == bomb_art && (a[0] == 0x2727 || a[0] == 0x2728)) {
        bool held = sm4sh_artl_bomb_held(c->w, c->e);
        if (a[0] == 0x2728 && !held) sm4sh_weapon_generate(c->w, c->e, (s32)bomb_art);
        *ret = a[0] == 0x2727 ? !held : 1;
        return true;
    }
    // ControlModule 0xE 0xA (2): the item commands, which pick the item throw's direction (common script_1180: 0x80 forward, 0x10 up, 0x20 down); an attack
    // with the bomb in hand and the stick at rest reads 0x40280 (sp_link_lw_throw_hit 432 .. 441), the forward light throw. The other directions and the
    // smash throws are not recorded: up and down tilts read their bits, the rest the forward one (divergence sm4sh.link.bomb-throw-dirs)
    if (f == X_LINK && id == 0x0E && n >= 2 && a[0] == 0xA && a[1] == 2 && sm4sh_artl_bomb_held(c->w, c->e)) {
        *ret = sm4sh_cmd_cat(sm4sh_cext(c->e), 2) | sm4sh_artl_item_cmd(c->e);
        return true;
    }
    if (f == X_LINK && id == 0x3E && n >= 1 && (a[0] == 4 || a[0] == 5 || a[0] == 0x11)) {
        bool held = sm4sh_artl_bomb_held(c->w, c->e);
        *ret = a[0] == 0x11 ? (held ? (strcmp(sm4sh_char(c->w, c->e)->base.name, "toonlink") ? 0x73u : 0x77u) : 0u) : held;   // (Toon Link's bomb: 119)
        return true;
    }
    const int g = f == X_KIRBY ? who_copy(c->w, c->e) : f;   // (Kirby's copy: the copied fighter's natives)
    if (g == X_KOOPA && id == 0x17 && n >= 2 && a[0] == 0 && (a[1] == kFuel[0].id || a[1] == kFuel[1].id) && (f == X_KIRBY || sm4sh_cext(c->e)->status == KOOPA_BREATH)) {
        u32 i = a[1] == kFuel[1].id;
        if (f == X_KIRBY) kirby_fuel(c->w, c->e, i);
        koopa_fuel_step(c->w, c->e, i, true);
        f32 *v = koopa_fuel(c->e, kFuel[i].id);
        *ret = asu_x(v ? *v : 0.0F);
        return true;
    }
    switch (SYS(id, n ? a[0] : 0)) {
    // Ness's / Lucas's own native 0x3EC (0, on): PSI Magnet's absorber on in the start's main (script_2314: `3ec 0 1`), off from the end callback
    // on the way out of the magnet's statuses (script_2312)
    case SYS(0x21, 0x3EC):
        if ((f != X_NESS && f != X_LUCAS) || n < 3) return false;
        absorber_set(c->w, c->e, a[2] != 0);
        *ret = 0;
        return true;
    // GroundModule 0x2724: 0 mid-stage (Ike's Quick Draw dash runs on while it reads 0: sp_ike_s_hold 410 `1a: 2724 -> 0`, the dash 11 ticks); the
    // shared table's 1 (the ledge test's tail, Fox's) ended the dash at once. What it answers at the stage's edge is not recorded
    // Ness's PK Flash and Lucas's PK Freeze (article 0; sm4sh_art_vet.c since PB-S4-VETERANS). Their charge (0x157) counts down while ArticleModule's
    // is_exist (0x2717) answers 1 and ends when it reads 0 after the release's detonate (0x2719), though the article lives on to its burst: the
    // detonate lets go of it. The engine keeps that answer in its own int 0x10FF0001 from the generate (0x2710) to the detonate (sp_ness_n_hold 396 ..
    // 420, the article's burst at 433). (PK Thunder, article 2, is the shared table's: its generate and is_exist)
    case SYS(0x20, 0x2710): case SYS(0x20, 0x2719): case SYS(0x20, 0x2717):
        if ((g != X_NESS && g != X_LUCAS) || n < 2 || a[1] != 0) return false;
        if (a[0] == 0x2717) {
            *ret = sm4sh_work_int(c->w, c->e, kPkOut) != 0;
            return true;
        }
        sm4sh_work_int_set(c->w, c->e, kPkOut, a[0] == 0x2710);
        if (a[0] == 0x2710) sm4sh_weapon_generate(c->w, c->e, 0);
        else sm4sh_artv_detonate(c->w, c->e, 0);
        *ret = 1;
        return true;
    // WorkModule 0xF (int, floor): one less, not below the floor (PK Flash's counters, ints 2 and 5: 15, 14, 13 .. a tick, sp_ness_n_hold 396 ..)
    case SYS(0x16, 0xF):
        if (n >= 3) {
            s32 v = sm4sh_work_int(c->w, c->e, a[1]);
            if (v > (s32)a[2]) sm4sh_work_int_set(c->w, c->e, a[1], v - 1);
        }
        *ret = 0;
        return true;
    // KineticModule 0x10 (energy, x, y): the energy's brake, as the exact bindings read it (claim sm4sh.s47.kin-params); Lucas's PK Thunder 2
    // brakes along its launch by column 7 from its script's flag 0xF (sp_lucas_hi_loop 471: 0.071 along 13.12 degrees, (2.4347, 0.5675) -> (2.3656, 0.5514))
    case SYS(0x10, 0x10):
        if (n >= 3) sm4sh_energy_param(c->e, (s32)a[1], 0, asf_x(a[2]), n >= 4 ? asf_x(a[3]) : 0.0F, n < 4);
        *ret = 0;
        return true;
    // ArticleModule 0x2718 (article): Samus's side special makes its missile with it (the Super Missile, article 6: sp_samus_s_ground 400 `20: 2718 6`,
    // the item that tick), as generate
    case SYS(0x20, 0x2718):   // (and Charizard's Flamethrower flame, article 0: sp_lizardon_n_flame 468 `20: 2718 0`)
        if ((f != X_SAMUS && f != X_LIZARDON) || n < 2) return false;
        sm4sh_weapon_generate(c->w, c->e, (s32)a[1]);
        *ret = 1;
        return true;
    // KineticModule 0x11 3 (0): the energies' sum's length (Ultimate's get_sum_speed_length, the main attribute). Aether's rise in the air (0x15F's
    // exec, script_2452) reads it to scale the root motion by his up special row's 0x7000000 (0.95) once he moves up: 9.469 on the rise's first tick,
    // 8.995 from the next (sp_ike_hi_air 432 .. 437; the game's 11: 3 0 -> 41177f9e at 433). Bound for Ike only; claim sm4sh.ike.aether-air-rise
    case SYS(0x11, 3):
        if (f != X_IKE) return false;
        {
            f32 s[2];
            sm4sh_sum_speed(c->e, s);
            *ret = asu_x(sm_sqrtf(s[0] * s[0] + s[1] * s[1]));
        }
        return true;
    case SYS(0x1A, 0x2724):
        if (f != X_IKE) return false;
        *ret = 0;
        return true;
    // KineticModule 0x14 (energy, x, y) is the energy's limit, as the exact bindings read it (claim sm4sh.s47.kin-params), not the stable speed of the
    // approximate table: Ike's dash sets its stop energy's limit -1 after its brake 0.1, and brakes (sp_ike_s_hold 411: 5.39, 5.29 ..)
    case SYS(0x10, 0x14):
        if (n >= 3) sm4sh_energy_param(c->e, (s32)a[1], 2, asf_x(a[2]), n >= 4 ? asf_x(a[3]) : 0.0F, n < 4);
        *ret = 0;
        return true;
    default:
        return false;
    }
}

bool sm4sh_msc_sys_s4x(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    // Corrin's Dragon Lunge leap (SpecialS 0x153 on the floor, script_2286 -> script_2264: change_kinetic(0x65), her own type): she leaves the
    // floor at once, the gravity energy at the S row's column 1 (2.05) falling by column 4 (0.145) a tick to her fall speed (1.65), the stop
    // energy at column 6 (0.65) forward unbraked, no root motion and no control; the landing is the MSC's (SpecialSLanding 0x15A, its stop
    // braked by her ground friction). sp_kamui_s_leap 380 .. 407: energy 1 2.05, 1.905 .. -1.65, energy 3 0.65 from 381, landing at 408 x -41.8;
    // the game shows the leap's first tick with the gravity set and nothing moved, the stop energy from the next. Claim sm4sh.kamui.lunge-leap.
    if (who(c->w, c->e) == X_KAMUI && id == 0x10 && n >= 2 && a[0] == 0 && a[1] == 0x65 && c->e->situation == SM_GROUND &&
        sm4sh_cext(c->e)->status == sm4sh_char(c->w, c->e)->msc_first + 1) {
        World *w = c->w;
        Entity *e = c->e;
        sm4sh_change_kinetic(w, e, 0x65);
        sm4sh_set_situation(w, e, SM_AIR);
        Sm4shExt *x = sm4sh_ext(e);
        x->en_on = 1u << S4_KE_DAMAGE | 1u << S4_KE_GROUND_MOVEMENT;
        for (int k = 0; k < S4_KE_COUNT; k++)
            if (k != S4_KE_DAMAGE && k != S4_KE_GROUND_MOVEMENT && k != S4_KE_JOSTLE) x->en[k].speed[0] = x->en[k].speed[1] = 0.0F;
        sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, sm4sh_work_float(w, e, 0x08000001u));
        sm4sh_gravity_accel(e, sm4sh_work_float(w, e, 0x08000004u));
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_reset(w, e, S4_KE_STOP, 0x16, 0.0F, 0.0F);
        x->mw.stop_accel = 0.0F;   // (the stop energy's speed comes on the next tick: sm4sh_msc_s4x_kinetics)
        *ret = 0;
        return true;
    }
    // Bowser's Whirling Fortress (0x157 on the floor, script_2291; 0x158 in the air, script_2290): KineticModule 0x15 on the control energy (its
    // Hi row's column 3, 1.3, on the floor; column 4, 1.6, in the air) is the speed the stick drives it to (sp_koopa_hi_ground_drift 382 .. 390:
    // 0.16 a tick to 1.3; sp_koopa_hi_air_drift 396 .. 442: 0.03 a tick to 1.41, where his air speed's 1.0 had capped both); the stop energy
    // the ground one's end resets (0xE on energy 3) brakes by twice his ground friction (419 ..: 1.3, 1.185, 1.07 .. 0; claim
    // sm4sh.koopa.fortress-travel)
    if (who(c->w, c->e) == X_KOOPA && id == 0x10 && n >= 3 && (sm4sh_cext(c->e)->status == sm4sh_char(c->w, c->e)->msc_first + 5 ||
                                                               sm4sh_cext(c->e)->status == sm4sh_char(c->w, c->e)->msc_first + 6)) {
        if (a[0] == 0x15 && a[1] == S4_KE_CONTROL) {
            Sm4shEnergy *en = &sm4sh_ext(c->e)->en[S4_KE_CONTROL];
            en->stable[0] = en->limit[0] = asf_x(a[2]);
            *ret = 1;
            return true;
        }
        if (a[0] == 0xE && a[1] == S4_KE_STOP && n >= 5 && c->e->situation == SM_GROUND) {
            sm4sh_energy_reset(c->w, c->e, S4_KE_STOP, (s32)a[2], asf_x(a[3]), asf_x(a[4]));
            sm4sh_ext(c->e)->en[S4_KE_STOP].brake[0] = 2.0F * sm4sh_fp(c->w, c->e, SM4SH_FP_GROUND_FRICTION);
            *ret = 0;
            return true;
        }
    }
    if (who(c->w, c->e) == X_KOOPAJR && ((id == 0x10 && n >= 1 && a[0] == 0) || (id == 0x18 && n >= 1 && a[0] == 5))) {
        const Sm4shExt *kx = sm4sh_cext(c->e);   // (the kart's speed before the change: koopajr_kart)
        s_kart_v[0] = (kx->en_on >> S4_KE_STOP & 1) ? kx->en[S4_KE_STOP].speed[0] : 0.0F;
        s_kart_grav = kx->en_on >> S4_KE_GRAVITY & 1;
        s_kart_v[1] = s_kart_grav ? kx->en[S4_KE_GRAVITY].speed[1] : 0.0F;
        s_kart_motion = (kx->en_on >> S4_KE_MOTION & 1) ? kx->en[S4_KE_MOTION].speed[0] : 0.0F;
        return false;
    }
    // Clown Cannon's shot (0x158): KineticModule 0x2710 (x, y) pushes him back along the stop energy, x times his facing, braked by his ground
    // friction (sp_koopajr_n_cannon 442: `10: 2710 bf4ccccd 0`, energy 3 -0.8 facing right, 3.40 -> -3.32 by 460; claim sm4sh.koopajr.cannon)
    if (who(c->w, c->e) == X_KOOPAJR && id == 0x10 && n >= 3 && a[0] == 0x2710) {
        f32 vx = asf_x(a[1]), vy = asf_x(a[2]);
        sm4sh_energy_reset(c->w, c->e, S4_KE_STOP, 0, vx * (f32)c->e->posture.facing, vy);
        sm4sh_energy_enable(c->e, S4_KE_STOP, true);
        *ret = 0;
        return true;
    }
    // Balloon Trip's flap (B again in the flight, the flap status 0x160): KineticModule 0x19 (energy, x, y) adds to the energy's speed: the control
    // energy's rise gains 0.14 (the flap's script, `10: 19 2 0 3e0f5c29`), then loses its 0.03 that tick as every tick (sp_murabito_tools 840: -0.03
    // -> 0.08; 865: -0.64 -> -0.53; claim sm4sh.murabito.balloon-flap)
    if (who(c->w, c->e) == X_MURABITO && id == 0x10 && n >= 4 && a[0] == 0x19 && a[1] < S4_KE_COUNT) {
        Sm4shEnergy *en = &sm4sh_ext(c->e)->en[a[1]];
        // (its x is not taken: the flight's drift (0x15F's `10: 19 2 3ce56042 0`, 0.028 a tick) leaves the control energy's own 0.018 a tick, sp_murabito_hi_air
        // 415 .. 420; every flap's x is 0)
        en->speed[1] += asf_x(a[3]);
        *ret = 1;
        return true;
    }
    if (who(c->w, c->e) == X_MURABITO && ((id == 0x10 && n >= 1 && a[0] == 0) || (id == 0x18 && n >= 1 && a[0] == 5))) {
        // (the flight's speed as it is before a change of kinetic type: the next flight status keeps it, see the post hook)
        const Sm4shEnergy *ce = &sm4sh_cext(c->e)->en[S4_KE_CONTROL];
        s_fly = ce->reset == S4_ENERGY_OWN && (sm4sh_cext(c->e)->en_on >> S4_KE_CONTROL & 1);
        s_fly_v[0] = ce->speed[0], s_fly_v[1] = ce->speed[1];
        s_fly_type = sm4sh_cext(c->e)->kinetic_type;
        return false;
    }
    int vf = who(c->w, c->e);
    if (vf >= X_LINK) return vet_sys(c, vf, id, a, n, ret);
    // Rosalina's Gravitational Pull: her SpecialLw's catch box (sys 0x31 0, 18 arguments, box kind 0x1D; sp_rosetta_lw_laser 392) is up for the status
    // (sm4sh_weapon.c sm4sh_grav_*; claim sm4sh.rosetta.pull-capture); 0x31 3 takes it down
    if (vf == X_ROSETTA && id == 0x31 && n >= 1) {
        if (a[0] == 0 && n >= 10 && a[9] == 0x1D) sm4sh_grav_box(c->w, c->e, true);
        else if (a[0] == 3) sm4sh_grav_box(c->w, c->e, false);
        else return false;
        *ret = 1;
        return true;
    }
    if (!sm4sh_msc_s4x_robin(c->w, c->e)) return false;
    Sm4shExt *x = sm4sh_ext(c->e);
    switch (SYS(id, n ? a[0] : 0)) {
    // MotionModule selector 9: the motion's rate now (Thunder's air / ground swap keeps it: script_2245 `L7 = sys13(9)` then `sys12(4, L7)`;
    // sp_reflet_n_air; the same native as Meta Knight's, claim sm4sh.s4p.motion-rate)
    case SYS(0x13, 9):
        *ret = asu_x(x->rate);
        return true;
    // ArticleModule generate (article): once in a status for each article. The air Thunder's landing switch (the air motion to the ground one) restarts
    // the motion script from its frame and the MSC asks again; the game makes one shot (sp_reflet_n_air 432, 446; claim sm4sh.reflet.thunder-article)
    case SYS(0x20, 0x2710): {
        u8 bit = (u8)(1u << ((n >= 2 ? a[1] : 0) & 7));
        if (x->mw.gen_wait & bit) {
            *ret = 0;
            return true;
        }
        x->mw.gen_wait |= bit;
        return false;
    }
    // Instance float 0x30, which the charge's main gives MotionModule as its rate: the hold animation's end over the frames to the next level, so
    // the loop wraps on each level (64 / 30, 64 / 70, 64 / 60: 2.1333, 0.9143, 1.0667, sp_reflet_n_tap 387, 418, 488; claim sm4sh.reflet.thunder-charge)
    case SYS(0x17, 0):
        if (n < 2 || a[1] != 0x30 || rel(c->w, c->e) != R_NHOLD) return false;
        {
            s32 lv = sm4sh_work_int(c->w, c->e, kThunderLevel);
            f32 d = thunder_threshold(c->w, c->e, lv + 1) - thunder_threshold(c->w, c->e, lv);
            const Sm4shMotionDef *m = sm4sh_motion_def(c->w, c->e, x->motion);
            *ret = asu_x(d > 0.0F && m ? m->end / d : 1.0F);
        }
        return true;
    // Robin's own natives (sys 0x21, FighterSpecializer_Reflet's; claim sm4sh.reflet.tome-queue): 0x3EC (kind, on, int) sets or clears bit `kind`
    // of the int (the tomes and the sword to drop: sp_reflet_lw_empty 650 `3ec 6 1 10000091`, the int reads 0x40 at 713); 0x3EB (from, to) writes the
    // lowest set bit's index of `from` into `to` (713: 6); 0x3EA (kind) and 0x3ED are the book's display; 0x3E8 answers 1 (every call recorded).
    case SYS(0x21, 0x3EC):
        if (n >= 4) {
            s32 v = sm4sh_work_int(c->w, c->e, a[3]);
            u32 bit = a[1] < 31 ? 1u << a[1] : 0u;
            sm4sh_work_int_set(c->w, c->e, a[3], (s32)(a[2] ? ((u32)v | bit) : ((u32)v & ~bit)));
        }
        *ret = 0;
        return true;
    case SYS(0x21, 0x3EB):
        if (n >= 3) {
            u32 v = (u32)sm4sh_work_int(c->w, c->e, a[1]);
            s32 k = -1;
            for (s32 i = 0; i < 31 && k < 0; i++)
                if (v >> i & 1) k = i;
            sm4sh_work_int_set(c->w, c->e, a[2], k);
        }
        *ret = 0;
        return true;
    case SYS(0x21, 0x3EA): case SYS(0x21, 0x3ED): case SYS(0x21, 0x3E9):
        *ret = 0;
        return true;
    case SYS(0x21, 0x3E8):
        *ret = 1;
        return true;
    // CancelModule is_enable_cancel in the tome throw (0x8C, motion 0x11E: no vl cancel frame): any action cuts it from its second tick (a side
    // special 17 frames in, sp_reflet_s_empty 980; an up smash 4 frames in, sword_empty 1020)
    case SYS(0x23, 0x2713):   // (and the revivals 0x16D / 0x16E: an up smash 4 frames in cuts 0x16E, sp_reflet_recharge 1640)
        if (x->status != 0x8C && x->status != 0x16D && x->status != 0x16E) return false;
        *ret = x->status_age > 0;
        return true;
    // EffectModule (sys 0x1C 0x2710 / 0x2712: the tome's glow, the sword's): presentation only
    case SYS(0x1C, 0x2710): case SYS(0x1C, 0x2712):
        *ret = 0;
        return true;
    default: return false;
    }
}
