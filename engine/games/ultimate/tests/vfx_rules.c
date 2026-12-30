// vfx_rules.c — the emitter-record rules of ult_vfx_rules.h on synthetic records (no game data): a mesh emitter's start angles turn its model only for
// kind 0x8C4 without bit 3 and with the low byte of 0x754 set (claims ult.vfx.fighter-mesh-xform, ult.vfx.mesh-start-angle-754); a script name by the fighters' naming
// (ult.vfx.weapon-unlisted-motion) and Lucario's aura kind and size (ult.lucario.aura-effect).
#include "../ult_draw_rules.h"
#include "../ult_vfx_rules.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// PB-U-FXFIX: the particle evaluator (ult_vfx_ptcl.inc, claim ult.vfx.ptcl) with the few helpers of ult_vfx.c it uses
typedef float f32;
typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t s32;
static u32 rd32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static f32 rdf(const u8 *p) { u32 w = rd32(p); f32 f; memcpy(&f, &w, 4); return f; }
static u32 rng(u32 *s) { u32 x = *s ? *s : 0x9E3779B9u; x ^= x << 13, x ^= x >> 17, x ^= x << 5; return *s = x; }
static f32 rnd01(u32 *s) { return (f32)(rng(s) & 0xFFFFFF) / 16777216.0F; }
static void eval_keys(const u8 *base, u32 n, f32 t, f32 out[3]) { (void)n, (void)t; for (int c = 0; c < 3; c++) out[c] = rdf(base + 4 * c); }
#define ULT_PTCL_EVAL_ONLY 1
#include "../ult_vfx_ptcl.inc"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void put32(uint8_t *rec, uint32_t off, uint32_t v)
{
    rec[off] = (uint8_t)v, rec[off + 1] = (uint8_t)(v >> 8), rec[off + 2] = (uint8_t)(v >> 16), rec[off + 3] = (uint8_t)(v >> 24);
}

static bool rule(uint32_t kind, uint32_t w754)
{
    static uint8_t rec[0xAC0];
    memset(rec, 0, sizeof rec);
    put32(rec, 0x8C4, kind);
    put32(rec, 0x754, w754);
    return ult_vfx_mesh_start_angles(rec);
}

int main(void)
{
    CHECK(rule(19, 0x1));            // DK's smash slap (P_DonkeySmashSlap ArcAlpha): Ry(50) turns it
    CHECK(!rule(27, 0x1000001));     // DK's down smash lines: kind 27, no particle turn
    CHECK(!rule(19, 0x100));         // Mewtwo's tail swipe (P_MewtwoTailAttack01 arc1_1): the start Rx(90) is not applied, it lies flat
    CHECK(!rule(27, 0x100));         // its arc2
    CHECK(rule(19, 0x1000001));      // DK's hand slap spikes (impact2_*): kind 19, low byte set
    CHECK(!rule(19, 0x1000100));     // SYS_PIYOPIYO's ring: low byte clear

    // PB-E8-FOX: a quarter sheet is a bright corner with thin arms; a full star, a glow and a ring are not (claim ult.vfx.quarter-sheet)
    {
        enum { N = 64 };
        static uint8_t img[N * N * 4];
        for (int corner = 1; corner <= 4; corner++) {
            memset(img, 0, sizeof img);
            for (int y = 0; y < N; y++)
                for (int x = 0; x < N; x++) {
                    const int cx = (corner == 1 || corner == 3) ? N - 1 : 0, cy = (corner == 1 || corner == 2) ? N - 1 : 0;
                    const double dx = (double)abs(x - cx) / N, dy = (double)abs(y - cy) / N;
                    const double a = (dx < 0.12 && dy < 0.12 ? 1.0 : 0.0) + (dx < 0.02 && dy < 0.7 ? 1.0 : 0.0) + (dy < 0.02 && dx < 0.7 ? 1.0 : 0.0);
                    img[(y * N + x) * 4 + 3] = a > 1.0 ? 255 : (uint8_t)(a * 255);
                }
            CHECK(ult_vfx_quarter_corner(img, N, N) == corner);
        }
        memset(img, 0, sizeof img);   // a full four-pointed star: the centre lit, the corners dark
        for (int y = 0; y < N; y++)
            for (int x = 0; x < N; x++) {
                const double dx = (double)abs(x - N / 2) / N, dy = (double)abs(y - N / 2) / N;
                img[(y * N + x) * 4 + 3] = (dx < 0.1 && dy < 0.1) || (dx < 0.02 && dy < 0.5) || (dy < 0.02 && dx < 0.5) ? 255 : 0;
            }
        CHECK(ult_vfx_quarter_corner(img, N, N) == 0);
        for (int i = 0; i < N * N; i++) img[i * 4 + 3] = 255;   // opaque
        CHECK(ult_vfx_quarter_corner(img, N, N) == 0);
    }

    // PB-E8-FOX: the smoke wedges (claim ult.vfx.attack-smoke-mesh): SYS_ATK_SMOKE's impact1 / 2, the horizontal smokes' impact1 .. 3 (B's impact1 is its own plane)
    CHECK(ult_vfx_attack_smoke_mesh("SYS_ATK_SMOKE", "impact1_f") && ult_vfx_attack_smoke_mesh("SYS_ATK_SMOKE", "impact2_b"));
    CHECK(!ult_vfx_attack_smoke_mesh("SYS_ATK_SMOKE", "impact3"));
    CHECK(ult_vfx_attack_smoke_mesh("SYS_H_SMOKE_A", "impact3_b") && ult_vfx_attack_smoke_mesh("SYS_H_SMOKE_A", "impact1_f"));
    CHECK(!ult_vfx_attack_smoke_mesh("SYS_H_SMOKE_B", "impact1") && ult_vfx_attack_smoke_mesh("SYS_H_SMOKE_B", "impact2_f"));
    CHECK(!ult_vfx_attack_smoke_mesh("SYS_RUN_SMOKE", "impact1_b") && !ult_vfx_attack_smoke_mesh("SYS_H_SMOKE_A", "smoke1"));
    CHECK(ult_vfx_quarter_name("ef_cmn_flash03") && ult_vfx_quarter_name("ef_fox_flash00") && ult_vfx_quarter_name("ef_item_parts02"));
    CHECK(!ult_vfx_quarter_name("ef_ness_line04") && !ult_vfx_quarter_name("ef_roy_sword02") && !ult_vfx_quarter_name(NULL));
    // PB-E8-FOX: emission duration (claim ult.vfx.emit-duration)
    CHECK(ult_vfx_emit_duration(40, 16, 20, 0, false, false, false, true));     // Fire Fox's charge flames, the second cycle
    CHECK(!ult_vfx_emit_duration(40, 16, 8, 0, false, false, false, true));     // still in the first
    CHECK(!ult_vfx_emit_duration(40, 16, 41, 0, false, false, false, true));    // the emission is over
    CHECK(!ult_vfx_emit_duration(1, 6, 7, 0, false, false, false, true));       // a single burst
    CHECK(!ult_vfx_emit_duration(40, 16, 20, 0, false, false, false, false));   // ef_common's
    CHECK(!ult_vfx_emit_duration(40, 16, 20, 0, true, false, false, true));     // a weapon's
    // PB-W-UFX-NODRAW: the particles an emission makes (claim ult.vfx.oneshot-min-one)
    CHECK(ult_vfx_emit_count(0.5F, 0, true, 1) == 1);    // DONKEY_GIANTPUNCH_HOLD spark1: one emission of rate 0.5 makes one particle
    CHECK(ult_vfx_emit_count(0.3F, 0, true, 1) == 1);    // its flash1
    CHECK(ult_vfx_emit_count(0.5F, 0, true, 4) == 0);    // a one-shot whose emissions reach a particle: the carry alone
    CHECK(ult_vfx_emit_count(0.5F, 1, true, 4) == 1);
    CHECK(ult_vfx_emit_count(0.5F, 0, false, 1) == 0);   // a continuous emitter: the carry alone
    CHECK(ult_vfx_emit_count(3.0F, 0, true, 1) == 3 && ult_vfx_emit_count(2.5F, 1, false, 1) == 3);
    CHECK(ult_vfx_emit_count(0.0F, 0, true, 1) == 0);    // no rate, no particle
    // PB-W-UFX-NODRAW: the cut shock's crescent turns by the hit's rotation (claim ult.vfx.hit-model-turn); the fitted hit sets' models do not
    CHECK(ult_vfx_hit_model_turn("SYS_HIT_CUT_SHOCK", 3));
    CHECK(!ult_vfx_hit_model_turn("SYS_HIT_CUT_SHOCK", 0));   // (a camera-facing model)
    CHECK(!ult_vfx_hit_model_turn("SYS_HIT_CUT", 3) && !ult_vfx_hit_model_turn("SYS_HIT_NORMAL_S", 3) && !ult_vfx_hit_model_turn("SYS_SHOCK", 3) && !ult_vfx_hit_model_turn(NULL, 3));
    // R7-U-HITFX: every hit set placed in the world stands in its request's frame (claim ult.vfx.hit-set-frame); other sets do not
    CHECK(ult_vfx_hit_set_frame("SYS_HIT_CUT") && ult_vfx_hit_set_frame("SYS_HIT_NORMAL_S") && ult_vfx_hit_set_frame("SYS_HIT_NORMAL_SHOCK"));
    CHECK(ult_vfx_hit_set_frame("DEMON_HIT_NORMAL_M") && ult_vfx_hit_set_frame("TRAIL_HIT_CUT_S"));
    CHECK(!ult_vfx_hit_set_frame("SYS_SHOCK") && !ult_vfx_hit_set_frame("SYS_DASH_SMOKE") && !ult_vfx_hit_set_frame(NULL));

    // PB-E2-CL: a handle's group elements (claim ult.eff.handle-group): 1-based from grp_start, the set + 1 in the high half
    {
        uint8_t grp[16 * 4];
        static const uint32_t cloud[16] = { 0x150001, 0x160001, 0x170001, 0x180001, 0x150001, 0x160001, 0x170001, 0x180001,
                                            0x1a0001, 0x1b0001, 0x1c0001, 0x1d0001, 0x1a0001, 0x1b0001, 0x1c0001, 0x1d0001 };   // (ef_cloud's table)
        for (uint32_t k = 0; k < 16; k++) put32(grp, 4 * k, cloud[k]);
        CHECK(ult_eff_group_set(grp, 16, 5, 0, 89) == 20);    // CLOUD_KYOGIRI_STROKE1_L: P_CloudKyogiriStroke1
        CHECK(ult_eff_group_set(grp, 16, 16, 0, 89) == 28);   // CLOUD_KYOGIRI_STROKE4_L_LB: P_CloudKyogiriStroke4LB (the table's last word)
        CHECK(ult_eff_group_set(grp, 16, 16, 1, 89) == -1);   // past the table
        CHECK(ult_eff_group_set(grp, 16, 0, 0, 89) == -1);    // no group
        CHECK(ult_eff_group_set(grp, 16, 1, 0, 20) == -1);    // a set past the package's
        put32(grp, 0, 0x6a0001), put32(grp, 4, 0x6b0001);
        CHECK(ult_eff_group_set(grp, 2, 1, 0, 198) == 105 && ult_eff_group_set(grp, 2, 1, 1, 198) == 106);   // SYS_BOMB_A: P_CmnBombMain1 + P_CmnBombStart1
    }
    // PB-E2-CL: the *_WORK effect kinds the fighters' set-up writes (claim ult.vfx.work-effect-kind)
    CHECK(ult_vfx_work_effect("cloud", 0, 0x100000C1u) == 0x111db1c826ull);   // cloud_sword_flare
    CHECK(ult_vfx_work_effect("cloud", 1, 0x100000C1u) == 0x12c8c58a38ull);   // cloud_sword_flare2 (odd costumes)
    CHECK(ult_vfx_work_effect("cloud", 6, 0x100000C3u) == 0x175f8557beull);   // cloud_climhazzard_sword
    CHECK(ult_vfx_work_effect("cloud", 0, 0x100000C5u) == 0);
    CHECK(ult_vfx_work_effect("brave", 0, 0x100000C6u) == 0x11fc7cb530ull);   // brave_swordflare1
    CHECK(ult_vfx_work_effect("brave", 5, 0x100000C6u) == 0x116575e48aull);   // brave_swordflare2 (costume 5: the table's second)
    CHECK(ult_vfx_work_effect("brave", 7, 0x100000C7u) == 0x1babdd3a3aull);   // brave_lightning_swordflare4
    CHECK(ult_vfx_work_effect("buddy", 0, 0x100000C2u) == 0x0fec74a3d3ull);    // buddy_flying_01 (costume 0)
    CHECK(ult_vfx_work_effect("buddy", 7, 0x100000C4u) == 0x10821a4a11ull);    // buddy_scatter_08
    CHECK(ult_vfx_work_effect("bayonetta", 0, 0x100000CCu) == 0x1aa30626aaull);    // bayonetta_attack_arc1_blue (costume 0)
    CHECK(ult_vfx_work_effect("bayonetta", 1, 0x100000D5u) == 0x1f133afb58ull);    // bayonetta_witchtwist_spiral_red
    CHECK(ult_vfx_work_effect("bayonetta", 0, 0x100000D6u) == 0);              // (EFFECT_KIND_11: not read)
    CHECK(ult_vfx_work_effect(NULL, 0, 0x100000C1u) == 0);
    {   // the script name of an unlisted motion (claim ult.vfx.weapon-unlisted-motion)
        char nm[64];
        ult_vfx_script_name("effect", "charge_max", nm, sizeof nm);
        CHECK(!strcmp(nm, "effect_chargemax"));   // Lucario's Aura Sphere at full charge
        ult_vfx_script_name("effect", "special_n_hold", nm, sizeof nm);
        CHECK(!strcmp(nm, "effect_specialnhold"));
        ult_vfx_script_name("effect", "move", nm, sizeof nm);
        CHECK(!strcmp(nm, "effect_move"));   // Din's Fire (no motion list: PB-E-SHZ)
        ult_vfx_script_name("effect", "charge_max", nm, 8);
        CHECK(!strcmp(nm, "effect_"));   // (cut at the buffer)
    }
    {   // Lucario's aura kind and size (claim ult.lucario.aura-effect; param_aurascale of vl.prc, the aura powers of 0 / 40 / 100 / 150 %)
        const UltAuraScale ap = { 0.4F, 0.6F, 1.2F, 1.35F, 0.31F, 0.71F };
        float sz = 0.0F;
        CHECK(ult_vfx_aura_kind(&ap, 0.66F, &sz) == 0 && sz > 0.46F && sz < 0.47F);   // 0 %: LUCARIO_HADOU (the game's log)
        CHECK(ult_vfx_aura_kind(&ap, 0.8692F, NULL) == 1);                            // 40 %: LUCARIO_HADOU_M
        CHECK(ult_vfx_aura_kind(&ap, 1.1876F, NULL) == 2);                            // 100 %: the L pair
        CHECK(ult_vfx_aura_kind(&ap, 1.67F, &sz) == 2 && sz == 1.2F);                // 150 %: clamped to max_scale
        CHECK(ult_vfx_aura_kind(&ap, 0.5F, &sz) == 0 && sz == 0.4F);                 // below min_aura_power
    }
    // PB-E3-SW (Sephiroth): the guard bubble's glow sets only in the guard statuses (claim ult.vfx.special-shield-sets)
    CHECK(ult_vfx_guard_glow(0x1B) && ult_vfx_guard_glow(0x1C) && ult_vfx_guard_glow(0x1E));   // GUARD_ON, GUARD, GUARD_DAMAGE
    CHECK(!ult_vfx_guard_glow(0x1F));                                                       // ESCAPE
    CHECK(!ult_vfx_guard_glow(479));                                                        // Sephiroth's Scintilla (SPECIAL_LW, sp_edge_ctr_d 350)
    {   // PB-U-WFX: the hit sets' random place offset (claim ult.vfx.hit-rand-ofs)
        CHECK(ult_vfx_hit_rand_kind(0x860b063au) == 0);   // collision_attr_cutup: the cut keeps the contact
        CHECK(ult_vfx_hit_rand_kind(0x604c88a3u) == 0);   // collision_attr_sting
        CHECK(ult_vfx_hit_rand_kind(0x135c5462u) == 2);   // collision_attr_rush: the rush table
        CHECK(ult_vfx_hit_rand_kind((uint32_t)0x0f8fd2b24ull) == 1);   // anything else (collision_attr_normal's low word here a stand-in)
        float lo = 1.0F, hi = -1.0F, sum = 0.0F;
        for (uint32_t t = 0; t < 4000; t++) {
            const float r = ult_vfx_hit_rand(t, t % 3, t % 7, t % 3);
            lo = r < lo ? r : lo, hi = r > hi ? r : hi, sum += r;
        }
        CHECK(lo >= -1.0F && hi < 1.0F && lo < -0.99F && hi > 0.99F);   // uniform over [-1, 1)
        CHECK(sum / 4000.0F > -0.05F && sum / 4000.0F < 0.05F);
        CHECK(ult_vfx_hit_rand(500, 1, 3, 0) == ult_vfx_hit_rand(500, 1, 3, 0));   // the same hit draws the same (replays, resimulation)
        CHECK(ult_vfx_hit_rand(500, 1, 3, 0) != ult_vfx_hit_rand(500, 1, 3, 1));
    }
    {   // PB-W-UFX-SPARK: the hit set's roll (claim ult.vfx.hit-rotz-roll)
        float lo = 7.0F, hi = -1.0F;
        for (uint32_t t = 0; t < 4000; t++) {
            const float z = ult_vfx_hit_rotz(t, t % 3, t % 7);
            lo = z < lo ? z : lo, hi = z > hi ? z : hi;
        }
        CHECK(lo >= 0.0F && hi < 6.2831854F && lo < 0.01F && hi > 6.27F);   // uniform over [0, 2 pi)
        CHECK(ult_vfx_hit_rotz(500, 1, 3) == ult_vfx_hit_rotz(500, 1, 3));
        CHECK(ult_vfx_hit_set_rolls("sys_hit_normal_s") && ult_vfx_hit_set_rolls("sys_hit_fire") && ult_vfx_hit_set_rolls("sys_hit_rush"));
        CHECK(ult_vfx_hit_set_rolls("demon_hit_normal_m"));   // (Kazuya's own set)
        CHECK(!ult_vfx_hit_set_rolls("sys_hit_cut") && !ult_vfx_hit_set_rolls("sys_hit_sting") && !ult_vfx_hit_set_rolls("sys_hit_normal_shock"));
        CHECK(!ult_vfx_hit_set_rolls("sys_hit_ice_shock") && !ult_vfx_hit_set_rolls("sys_s_jump") && !ult_vfx_hit_set_rolls(NULL));
    }
    {   // PB-E6-INK: the colour works an effect script reads (claim ult.vfx.work-colour): Inkling's FLOAT_INK_R .. B and each weapon's own FLOAT_R .. B
        CHECK(ult_vfx_work_colour("inkling", NULL, 0x4Fu) == 0 && ult_vfx_work_colour("inkling", "inkling", 0x51u) == 2);
        CHECK(ult_vfx_work_colour("inkling", NULL, 0x52u) == -1 && ult_vfx_work_colour("inkling", NULL, 0x3u) == -1);
        CHECK(ult_vfx_work_colour("inkling", "inkling_brush", 0x3u) == 0 && ult_vfx_work_colour("inkling", "inkling_brush", 0x5u) == 2);
        CHECK(ult_vfx_work_colour("inkling", "inkling_splashbomb", 0xAu) == 1 && ult_vfx_work_colour("inkling", "inkling_splashbomb", 0x3u) == -1);
        CHECK(ult_vfx_work_colour("inkling", "inkling_inkbullet", 0x7u) == 2 && ult_vfx_work_colour("inkling", "inkling_roller", 0x4u) == 0);
        CHECK(ult_vfx_work_colour("cloud", NULL, 0x4Fu) == -1 && ult_vfx_work_colour(NULL, NULL, 0x4Fu) == -1);   // (only Inkling's module has them)
        CHECK(ult_vfx_work_colour("inkling", "inkling_unknown", 0x3u) == -1);
    }
    {   // PB-E7-MARIO: the attack lines' cylinder (claim ult.vfx.attack-cylinder): its model's z is the script frame's forward
        CHECK(ult_vfx_attack_cylinder("SYS_ATTACK_LINE", "cylinder1") && ult_vfx_attack_cylinder("SYS_ATTACK_LINE_B", "cylinder1"));
        CHECK(ult_vfx_quad_flare_tex("ef_cmn_flare00") && ult_vfx_quad_flare_tex("ef_cmn_flare01") && ult_vfx_quad_flare_tex("ef_cmn_flare03"));
        CHECK(!ult_vfx_quad_flare_tex("ef_cmn_flare02") && !ult_vfx_quad_flare_tex("ef_cmn_grade00") && !ult_vfx_quad_flare_tex(NULL));
        CHECK(!ult_vfx_attack_cylinder("SYS_ATTACK_LINE", "line1") && !ult_vfx_attack_cylinder("SYS_ATTACK_ARC", "arccylinder2") && !ult_vfx_attack_cylinder(NULL, "cylinder1"));
        float ax[3][3] = { { -1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };   // a fighter facing left: x forward = -x
        ult_vfx_attack_cylinder_axes(ax);
        CHECK(ax[2][0] == -1 && ax[2][1] == 0 && ax[2][2] == 0);       // the model's z lies along the facing
        CHECK(ax[0][2] == 1 && ax[1][1] == 1);                         // x across (the script's z), y up
    }
    {   // PB-E10-LINK: a flat model has no rim fade (claim ult.vfx.flat-no-rim) and the whirlwinds' foot request is full size (claim ult.vfx.whirlwind-foot-size)
        CHECK(ult_vfx_mesh_flat(25.6F, 0.0F, 25.6F) && ult_vfx_mesh_flat(17.6F, 0.5F, 18.1F));   // p_linkkaitengirisword_line2 (y 0), line3 (y -0.25 .. 0.25)
        CHECK(!ult_vfx_mesh_flat(53.2F, 31.1F, 53.2F) && !ult_vfx_mesh_flat(8.0F, 8.0F, 0.7F * 8.0F));   // p_donkeyhandslap_impact1 (a solid funnel)
        CHECK(!ult_vfx_mesh_flat(0.0F, 0.0F, 0.0F));
        CHECK(ult_vfx_whirlwind("SYS_WHIRLWIND_L") && ult_vfx_whirlwind("SYS_WHIRLWIND_R") && !ult_vfx_whirlwind("SYS_V_SMOKE_A") && !ult_vfx_whirlwind(NULL));
    }
    {   // PB-U-MODELS-B (claim ult.vfx.plane-emitter-xz-model): the thinnest axis of a kind 4 / 6 model picks the order of its turn and its lay-down
        CHECK(ult_vfx_mesh_thin_axis(45.1F, 9.6F, 45.1F) == 1);    // p_cmnspinwind_wind1: lies in x-z, turned first
        CHECK(ult_vfx_mesh_thin_axis(46.2F, 46.5F, 12.2F) == 2);   // p_donkeyattackarc_wind0: flat in x-y, laid down first
        CHECK(ult_vfx_mesh_thin_axis(1.0F, 1.0F, 1.0F) == 0);
    }
    {   // ULT-ENTRY-FX (claims ult.vfx.plane-emitter-k6-standing, ult.vfx.sprite-ramp-mask): a solid kind 6 model stands, a flat one lies down; the ramps by name
        CHECK(!ult_vfx_k6_lays(20.0F, 10.0F));   // (a capsule-like cylinder, SAMUS_ENTRY glass1: as deep as it is wide)
        CHECK(ult_vfx_k6_lays(0.0F, 25.0F) && ult_vfx_k6_lays(0.4F, 25.0F) && !ult_vfx_k6_lays(0.6F, 25.0F));
        CHECK(ult_vfx_k6_lays3(45.0F, 9.6F, 45.0F));    // (DONKEY_SPIN_WIND's ring, flat in its x-z plane: laid, claim ult.vfx.plane-emitter-k6-xz-ring)
        CHECK(!ult_vfx_k6_lays3(10.0F, 20.0F, 10.0F));  // (the capsule: taller than wide, stands)
        CHECK(ult_vfx_k6_lays3(25.0F, 25.0F, 0.2F));    // (flat in x-y: laid, as ult_vfx_k6_lays)
        CHECK(ult_vfx_ramp_tex("ef_cmn_grade07") && ult_vfx_ramp_tex("ef_cmn_grade00") && !ult_vfx_ramp_tex("ef_cmn_line17") && !ult_vfx_ramp_tex(NULL));
    }
    {   // PB-U-FXFIX (claim ult.vfx.ptcl): emission by the record. 0x808 is the interval between emissions, not a start delay; 0x7F4 is the first frame
        static uint8_t rec[0xAC0];
        static UpP pt[UP_MAX];
        (void)up_cell;
        const float one = 1.0F, half = 0.5F, base = 3.0F;
        uint32_t w;
        memset(rec, 0, sizeof rec);
        rec[0x7F0] = 1, put32(rec, 0x7F4, 2), put32(rec, 0x808, 3), put32(rec, 0x7FC, 6), put32(rec, 0x8B8, 4);   // one-shot: frames 2 and 6, life 4
        memcpy(&w, &one, 4), put32(rec, 0x800, w), put32(rec, 0xC0, w);                                               // one particle each, no drag
        memcpy(&w, &half, 4), put32(rec, 0x964, w);                                                                  // 0.5 a frame away from the point
        memcpy(&w, &base, 4), put32(rec, 0x9C0, w), put32(rec, 0x9C4, w), put32(rec, 0x9C8, w);
        CHECK(up_eval(rec, NULL, 7, 1.0F, -1.0F, pt, UP_MAX) == 0);    // before the first frame
        CHECK(up_eval(rec, NULL, 7, 2.0F, -1.0F, pt, UP_MAX) == 1 && pt[0].age == 0.0F && pt[0].sc[0] == 3.0F);
        CHECK(up_eval(rec, NULL, 7, 5.0F, -1.0F, pt, UP_MAX) == 1 && pt[0].age == 3.0F);
        {
            const float r = sqrtf(pt[0].pos[0] * pt[0].pos[0] + pt[0].pos[1] * pt[0].pos[1] + pt[0].pos[2] * pt[0].pos[2]);
            CHECK(fabsf(r - 2.0F) < 1e-4F);            // four steps of 0.5: one made at birth, three since (claim ult.vfx.particle-clock)
            CHECK(fabsf(pt[0].t - 0.75F) < 1e-6F && fabsf(pt[0].dp[0] * pt[0].dp[0] + pt[0].dp[1] * pt[0].dp[1] + pt[0].dp[2] * pt[0].dp[2] - 0.25F) < 1e-5F);
        }
        CHECK(up_eval(rec, NULL, 7, 6.0F, -1.0F, pt, UP_MAX) == 1 && pt[0].age == 0.0F);    // the first is over (life 4), the second just made
        CHECK(up_eval(rec, NULL, 7, 10.0F, -1.0F, pt, UP_MAX) == 0);   // six frames of emission at interval 3: no third
        put32(rec, 0x7F4, 0), put32(rec, 0x808, 9), put32(rec, 0x7FC, 1);       // SYS_FLAME's flareBase: interval 9, shown from the request's first frame
        CHECK(up_eval(rec, NULL, 7, 0.0F, -1.0F, pt, UP_MAX) == 1);
        rec[0x838] = 2, put32(rec, 0x880, 2);                                    // a circle in two equal parts: two particles, opposite
        memcpy(&w, &one, 4), put32(rec, 0x85C, w), put32(rec, 0x864, w), put32(rec, 0x868, w), put32(rec, 0x870, w);
        CHECK(up_eval(rec, NULL, 7, 0.0F, -1.0F, pt, UP_MAX) == 2);
        CHECK(fabsf(pt[0].pos[0] + pt[1].pos[0]) < 1e-4F && fabsf(pt[0].pos[2] + pt[1].pos[2]) < 1e-4F && pt[0].pos[1] == 0.0F);
        {   // claim ult.vfx.arc-centre: 90 degrees about 180 in 5 equal parts: -45 .. +45 of -z, the ends included, the middle one on the axis
            const float sw = 1.5707963F, mid = 3.1415927F;
            memcpy(&w, &sw, 4), put32(rec, 0x840, w), memcpy(&w, &mid, 4), put32(rec, 0x848, w), put32(rec, 0x880, 5);
            CHECK(up_eval(rec, NULL, 7, 0.0F, -1.0F, pt, UP_MAX) == 5);
            // (radius 1 and one step of 0.5 outward at age 0)
            CHECK(fabsf(pt[2].pos[0]) < 1e-4F && fabsf(pt[2].pos[2] + 1.5F) < 1e-4F);
            CHECK(fabsf(pt[0].pos[0] + pt[4].pos[0]) < 1e-4F && fabsf(fabsf(pt[0].pos[0]) - 1.5F * 0.70710678F) < 1e-4F && fabsf(pt[0].pos[2] + 1.5F * 0.70710678F) < 1e-4F);
            CHECK(fabsf(fabsf(pt[1].pos[0]) - 1.5F * 0.38268343F) < 1e-4F && pt[1].pos[2] < 0.0F);
            // claim ult.vfx.equal-parts-burst: emitting over several frames (0x7FC 3, every frame), the parts no longer multiply: one particle an emission
            put32(rec, 0x7FC, 3), put32(rec, 0x808, 0);
            CHECK(up_eval(rec, NULL, 7, 0.0F, -1.0F, pt, UP_MAX) == 1 && up_eval(rec, NULL, 7, 2.0F, -1.0F, pt, UP_MAX) == 3);
            put32(rec, 0x7FC, 1), put32(rec, 0x808, 9);
            put32(rec, 0x840, 0), put32(rec, 0x848, 0), put32(rec, 0x880, 2);
        }
        rec[0x8B2] = 0;
        const float ang = 1.5F;
        memcpy(&w, &ang, 4), put32(rec, 0x708, w);
        CHECK(up_eval(rec, NULL, 7, 0.0F, -1.0F, pt, UP_MAX) == 2 && pt[0].rot[2] == 0.0F);   // a start angle without its axis flag does not turn the particle
        rec[0x8B2] = 1;
        CHECK(up_eval(rec, NULL, 7, 0.0F, -1.0F, pt, UP_MAX) == 2 && pt[0].rot[2] == 1.5F);
    }
    {   // PB-U-PTCLALL (claim ult.vfx.emitter-anim): the emitter animations. PIKACHU_ROCKET_HOLD2 flare1_add2: "EASL" 0.7 at 0, 1.4 at 60 over a base size of 1;
        // a particle keeps the size of the frame it was made on (the game's instance attribute: 0.863 for a birth at 14, 1.4 past 60)
        static uint8_t rec[0xAC0], easl[12 + 32], eatr[12 + 32];
        static UpP pt[UP_MAX];
        const uint8_t *ea[ULT_EA_N] = { 0 };
        const float one = 1.0F, k0[4] = { 0.7F, 0.7F, 0.7F, 0.0F }, k1[4] = { 1.4F, 1.4F, 1.4F, 60.0F };
        float v[3] = { 9.0F, 9.0F, 9.0F };
        uint32_t w;
        memset(rec, 0, sizeof rec);
        put32(rec, 0x808, 6), put32(rec, 0x7FC, 1), put32(rec, 0x8B8, 7);   // every 7th frame, life 7, not one-shot
        memcpy(&w, &one, 4), put32(rec, 0x800, w), put32(rec, 0xC0, w), put32(rec, 0x9C0, w), put32(rec, 0x9C4, w), put32(rec, 0x9C8, w);
        easl[0] = 1, put32(easl, 4, 2), memcpy(easl + 12, k0, 16), memcpy(easl + 28, k1, 16);
        CHECK(ult_vfx_emitter_anim(easl, 30.0F, v) && fabsf(v[0] - 1.05F) < 1e-5F);
        CHECK(ult_vfx_emitter_anim(easl, 90.0F, v) && v[0] == 1.4F);            // held after the last key
        easl[1] = 1;
        CHECK(ult_vfx_emitter_anim(easl, 90.0F, v) && fabsf(v[0] - 1.05F) < 1e-5F);   // a looping track wraps at its last key
        easl[1] = 0;
        CHECK(!ult_vfx_emitter_anim(NULL, 0.0F, v));
        CHECK(up_eval(rec, NULL, 7, 16.0F, -1.0F, pt, UP_MAX) == 1 && pt[0].sc[0] == 1.0F);
        ea[ULT_EA_PSIZE] = easl;
        CHECK(up_eval(rec, ea, 7, 16.0F, -1.0F, pt, UP_MAX) == 1 && pt[0].age == 2.0F && fabsf(pt[0].sc[0] - (0.7F + 0.7F * 14.0F / 60.0F)) < 1e-5F);   // born at 14
        CHECK(up_eval(rec, ea, 7, 20.0F, -1.0F, pt, UP_MAX) == 1 && pt[0].age == 6.0F && fabsf(pt[0].sc[0] - (0.7F + 0.7F * 14.0F / 60.0F)) < 1e-5F);   // the same particle, the same size
        // an animated emission rate ("EATR"): 2 a frame falling to 0 at frame 2 gives 2 + 1 particles, then none
        const float r0[4] = { 2.0F, 0.0F, 0.0F, 0.0F }, r1[4] = { 0.0F, 0.0F, 0.0F, 2.0F };
        eatr[0] = 1, put32(eatr, 4, 2), memcpy(eatr + 12, r0, 16), memcpy(eatr + 28, r1, 16);
        put32(rec, 0x808, 0), put32(rec, 0x8B8, 100);
        ea[ULT_EA_PSIZE] = NULL, ea[ULT_EA_RATE] = eatr;
        CHECK(up_eval(rec, ea, 7, 0.0F, -1.0F, pt, UP_MAX) == 2);
        CHECK(up_eval(rec, ea, 7, 10.0F, -1.0F, pt, UP_MAX) == 3);
        CHECK(up_eval(rec, ea, 7, 10.0F, 0.0F, pt, UP_MAX) == 2);   // (claim ult.vfx.endless-emitter) the emission stopped on frame 0: the two made then live on
        CHECK(up_eval(rec, ea, 7, 200.0F, 0.0F, pt, UP_MAX) == 0);
        // (claim ult.vfx.colour-random) a colour track of kind 3 is a palette: each particle takes one entry (all key times 0), not the first
        {
            const float pal[2][4] = { { 1.0F, 0.0F, 0.0F, 0.0F }, { 0.0F, 1.0F, 0.0F, 0.0F } };
            int red = 0, green = 0;
            rec[0x99C] = 3, put32(rec, 0x60, 2), memcpy(rec + 0x3C0, pal, sizeof pal);
            for (uint32_t sd = 1; sd <= 40; sd++)
                if (up_eval(rec, NULL, sd * 2654435761u, 0.0F, -1.0F, pt, UP_MAX) >= 1) red += pt[0].c0[0] == 1.0F && pt[0].c0[1] == 0.0F, green += pt[0].c0[1] == 1.0F && pt[0].c0[0] == 0.0F;
            CHECK(red > 5 && green > 5 && red + green == 40);
        }
    }
    {   // PB-U-PTCL2 (claim ult.vfx.scale-wave): FOX_REF_LOOP's hexagons. ref3: amplitude 0.25, period 6, random phase 1; the game draws it at 0.796 x its
        // size at ages 0 and 12 with the particle's random 0.1417; ref1_1 (0.4, 8) at 0.674 and at 0.779 at age 13
        static uint8_t rec[0xAC0];
        static UpP pt[UP_MAX];
        float o[3];
        uint32_t w;
        const float amp = 0.25F, per = 6.0F, one = 1.0F, amp2 = 0.4F, per2 = 8.0F;
        memset(rec, 0, sizeof rec);
        memcpy(&w, &amp, 4), put32(rec, 0xE0, w);
        memcpy(&w, &per, 4), put32(rec, 0xE8, w);
        memcpy(&w, &one, 4), put32(rec, 0xF0, w);
        CHECK(!ult_vfx_scale_wave(rec, 0.0F, 0.1417F, o) && o[0] == 1.0F);   // no kind, no flag: no wave
        rec[0x9E7] = 8, rec[0x9E5] = 1;
        CHECK(ult_vfx_scale_wave(rec, 0.0F, 0.1417F, o) && fabsf(o[0] - 0.796F) < 2e-3F && o[1] == o[0] && o[2] == 1.0F);
        CHECK(ult_vfx_scale_wave(rec, 12.0F, 0.1417F, o) && fabsf(o[0] - 0.796F) < 2e-3F);
        CHECK(ult_vfx_scale_wave(rec, 3.0F, 0.0F, o) && fabsf(o[0] - 1.0F) < 1e-4F);   // half a period on: the full size
        memcpy(&w, &amp2, 4), put32(rec, 0xE0, w);
        memcpy(&w, &per2, 4), put32(rec, 0xE8, w);
        CHECK(ult_vfx_scale_wave(rec, 0.0F, 0.1417F, o) && fabsf(o[0] - 0.674F) < 2e-3F);
        CHECK(ult_vfx_scale_wave(rec, 13.0F, 0.1417F, o) && fabsf(o[0] - 0.779F) < 2e-3F);
        rec[0x9E7] = 32;   // the square wave: the first half of a period at 1 - amplitude
        CHECK(ult_vfx_scale_wave(rec, 1.0F, 0.0F, o) && fabsf(o[0] - 0.6F) < 1e-4F);
        CHECK(ult_vfx_scale_wave(rec, 5.0F, 0.0F, o) && o[0] == 1.0F);
        rec[0x9E7] = 16;   // the saw
        CHECK(ult_vfx_scale_wave(rec, 4.0F, 0.0F, o) && fabsf(o[0] - 0.8F) < 1e-4F);
        rec[0x9E5] = 0, rec[0x9E4] = 1;   // on the alpha alone
        CHECK(ult_vfx_scale_wave(rec, 4.0F, 0.0F, o) && o[0] == 1.0F && fabsf(o[2] - 0.8F) < 1e-4F);
        // (claim ult.vfx.fade-out) PIKACHU_ROCKET_HOLD2 after its effect is told to end: flash1 (0x755, fade 6) 0.833 one frame on, gone at six and still
        // emitting meanwhile; with 0x754 too the emission stops; with neither flag the alpha stays and the emission stops
        bool em = false;
        memset(rec, 0, sizeof rec);
        rec[0x755] = 1, put32(rec, 0x768, 6);
        CHECK(fabsf(ult_vfx_fade_out(rec, 1.0F, &em) - 0.8333F) < 1e-3F && em);
        CHECK(ult_vfx_fade_out(rec, 6.0F, &em) == 0.0F && !em);
        rec[0x754] = 1;
        CHECK(fabsf(ult_vfx_fade_out(rec, 3.0F, &em) - 0.5F) < 1e-5F && !em);
        rec[0x755] = 0;
        CHECK(ult_vfx_fade_out(rec, 3.0F, &em) == 1.0F && !em);
        // through the evaluator: every 7th frame, life 7; told to end on frame 20, a fading emitter still makes its particle of frame 21 at 12 / 13 of its alpha
        memset(rec, 0, sizeof rec);
        put32(rec, 0x808, 6), put32(rec, 0x7FC, 1), put32(rec, 0x8B8, 7), put32(rec, 0x768, 13);
        memcpy(&w, &one, 4), put32(rec, 0x800, w), put32(rec, 0xC0, w), put32(rec, 0x9C0, w), put32(rec, 0x9AC, w);
        CHECK(up_eval(rec, NULL, 7, 22.0F, 20.0F, pt, UP_MAX) == 0);   // neither flag: the particle of frame 14 is over, none made after the end
        rec[0x755] = 1;
        CHECK(up_eval(rec, NULL, 7, 22.0F, 20.0F, pt, UP_MAX) == 1 && pt[0].age == 1.0F && fabsf(pt[0].a0 - 11.0F / 13.0F) < 1e-5F);
        CHECK(up_eval(rec, NULL, 7, 33.0F, 20.0F, pt, UP_MAX) == 0);   // thirteen frames on: gone
        CHECK(fabsf(ult_vfx_hitstop_rate() * 44.0F - 1.0F) < 1e-6F);    // (claim ult.vfx.hitstop-rate)
        {   // (claim ult.vfx.fields) the spin field of MARIO_SUPERMANT_WIND_L kirakira1 (0.2618 rad a frame about y, 0.05 outward): the game's particle goes
            // from (-1.077, 0.6303, 0.5226) with velocity (-0.08391, 0.6582, 0.6561) to (-1.469, 1.289, 0.8634)
            static uint8_t spn[32], cov[32];
            const uint8_t *fld[ULT_EA_N] = { 0 };
            const float rot = 0.2618F, out = 0.05F, tgt[4] = { 4.0F, 0.0F, 0.0F, 0.25F };
            float pos[3] = { -1.077F - 0.08391F, 0.6303F + 0.6582F, 0.5226F + 0.6561F }, vel[3] = { 0.0F, 0.0F, 0.0F };
            memcpy(spn, &rot, 4), put32(spn, 4, 1), memcpy(spn + 8, &out, 4);
            fld[ULT_EA_FSPN] = spn;
            ult_vfx_fields(fld, pos, vel, 0, NULL, NULL, NULL);
            CHECK(fabsf(pos[0] + 1.469F) < 2e-3F && fabsf(pos[1] - 1.2885F) < 1e-4F && fabsf(pos[2] - 0.8634F) < 2e-3F);
            // a convergence toward (4, 0, 0) by a quarter a frame
            fld[ULT_EA_FSPN] = NULL, fld[ULT_EA_FCOV] = cov;
            memcpy(cov + 4, tgt, 16);
            pos[0] = 0.0F, pos[1] = 0.0F, pos[2] = 0.0F;
            ult_vfx_fields(fld, pos, vel, 0, NULL, NULL, NULL);
            CHECK(pos[0] == 1.0F && pos[1] == 0.0F);
        }
        {   // PB-W-UFX-NOISE (claims ult.vfx.curl-noise, ult.vfx.wave-field) on a synthetic 4^3 table: cell (i, j, k) holds (i, j, k) x 10 / 127.
            // The rules were compared with main 13.0.2's own sub_98450 / sub_98930 / sub_973e0 / sub_97f00 run on random inputs (an emulator over the
            // code, the real table): within 4e-6 (curl) and 5e-5 (wave), float rounding.
            static int8_t tab[4 * 4 * 4 * 3];
            for (int i = 0; i < 4; i++)
                for (int j = 0; j < 4; j++)
                    for (int k = 0; k < 4; k++)
                        tab[3 * ((i * 4 + j) * 4 + k)] = (int8_t)(10 * i), tab[3 * ((i * 4 + j) * 4 + k) + 1] = (int8_t)(10 * j), tab[3 * ((i * 4 + j) * 4 + k) + 2] = (int8_t)(10 * k);
            static uint8_t cl[0x24], rnd[0xD0];
            float p[3] = { 5.75F, -2.5F, 1.25F }, o[3];
            ult_vfx_curl_sample(tab, 4, cl, p, o);   // nearest: (|5| mod 4, |-2|, 1) = (1, 2, 1)
            CHECK(fabsf(o[0] - 10.0F / 127.0F) < 1e-6F && fabsf(o[1] - 20.0F / 127.0F) < 1e-6F && fabsf(o[2] - 10.0F / 127.0F) < 1e-6F);
            cl[0] = 1;   // trilinear: x between 1 and 2 at 0.75; y from 2 toward the mirrored next (-(-2) - 1 = 1) by -0.5; z between 1 and 2 at 0.25
            ult_vfx_curl_sample(tab, 4, cl, p, o);
            CHECK(fabsf(o[0] - 17.5F / 127.0F) < 1e-5F && fabsf(o[1] - 25.0F / 127.0F) < 1e-5F && fabsf(o[2] - 12.5F / 127.0F) < 1e-5F);
            // the field: vel += power x the table at speed x clock + pos x scale + offset (offset x the first random with byte 1)
            const float sp[3] = { 1.0F, 0.0F, 0.0F }, pw[3] = { 2.0F, 2.0F, 2.0F }, sc = 0.5F, of = 1.0F;
            memcpy(cl + 4, sp, 12), memcpy(cl + 0x10, pw, 12), memcpy(cl + 0x1C, &sc, 4), memcpy(cl + 0x20, &of, 4);
            cl[0] = 0, cl[1] = 1;
            UltVfxFieldCtx cx = { .etime = 2.0F, .rnd = { 0.5F, 0.0F, 0.0F }, .curl = tab, .cn = 4 };
            const uint8_t *fld[ULT_EA_N] = { 0 };
            fld[ULT_EA_FCLN] = cl;
            float pos[3] = { 2.0F, 4.0F, 6.0F }, vel[3] = { 0.0F, 0.0F, 0.0F };
            ult_vfx_fields(fld, pos, vel, 0, NULL, NULL, &cx);   // the point (2 + 1 + 0.5, 2 + 0.5, 3 + 0.5): cell (3, 2, 3)
            CHECK(fabsf(vel[0] - 60.0F / 127.0F) < 1e-5F && fabsf(vel[1] - 40.0F / 127.0F) < 1e-5F && fabsf(vel[2] - 60.0F / 127.0F) < 1e-5F);
            vel[0] = vel[1] = vel[2] = 0.0F;
            ult_vfx_fields(fld, pos, vel, 0, NULL, NULL, NULL);   // no context: nothing
            CHECK(vel[0] == 0.0F && vel[1] == 0.0F);
            // the wave field: pos += amp x (W(b) - W(a)), W = 4 sin(x / 0.6) + 3 sin(x / 0.42) + 2 sin(x / 0.23) + 1.5 sin(x / 0.15)
            const float amp[3] = { 1.0F, 0.0F, 2.0F }, oct[8] = { 4.0F, 3.0F, 2.0F, 1.5F, 0.6F, 0.42F, 0.23F, 0.15F };
            const int32_t T = 100;
            memcpy(rnd + 4, amp, 12), memcpy(rnd + 0x10, &T, 4), memcpy(rnd + 0x1C, oct, 32);
            fld[ULT_EA_FCLN] = NULL, fld[ULT_EA_FRND] = rnd;
            cx.age = 10.0F, cx.rnd[0] = 0.25F, cx.rnd[2] = 0.0F;
            pos[0] = pos[1] = pos[2] = 0.0F;
            ult_vfx_fields(fld, pos, vel, 0, NULL, NULL, &cx);
            const double w = 6.283185307 / 100.0, ax = (10.0 + 25.0) * w, az = 10.0 * w;
#define W_(x) (4.0 * sin((x) / 0.6) + 3.0 * sin((x) / 0.42) + 2.0 * sin((x) / 0.23) + 1.5 * sin((x) / 0.15))
            CHECK(fabs(pos[0] - (W_(ax + w) - W_(ax))) < 1e-4 && pos[1] == 0.0F && fabs(pos[2] - 2.0 * (W_(az + w) - W_(az))) < 1e-4);
            rnd[2] = 1, cx.drag = 0.9F;   // byte 2: the time under the drag, (1 - 0.9^10) / 0.1
            pos[0] = 0.0F;
            ult_vfx_fields(fld, pos, vel, 0, NULL, NULL, &cx);
            const double td = (1.0 - pow(0.9, 10.0)) / 0.1, bx = (td + 25.0) * w;
            CHECK(fabs(pos[0] - (W_(bx + w) - W_(bx))) < 1e-4);
#undef W_
        }
    }
    {   // claim ult.vfx.velocity-stretch: a 2 x 2 square, the step along x: the x side grows by 1.4142 x the step, y stays; a corner on the step's normal stays
        const float c[3] = { 0.0F, 0.0F, 0.0F }, sv[3] = { 1.0F, 0.0F, 0.0F };
        float a[3] = { 1.0F, 1.0F, 0.0F }, b[3] = { -1.0F, 1.0F, 0.0F }, n[3] = { 0.0F, 3.0F, 0.0F };
        ult_vfx_velocity_stretch(a, c, sv), ult_vfx_velocity_stretch(b, c, sv), ult_vfx_velocity_stretch(n, c, sv);
        CHECK(fabsf((a[0] - b[0]) - (2.0F + 1.41421356F)) < 1e-4F && a[1] == 1.0F && b[1] == 1.0F && n[0] == 0.0F && n[1] == 3.0F);
        const unsigned char recz[0x8A0] = { 0 };
        CHECK(!ult_vfx_rec_ztest(recz) && ult_vfx_rec_cull(recz) == 0 && ult_vfx_rec_camera_offset(recz) == 0.0F && !ult_vfx_rec_particle_stays(recz));
        unsigned char recs[0x8A0] = { 0 };
        recs[0x753] = 1, recs[0x899] = 1, recs[0x89F] = 2;
        CHECK(ult_vfx_rec_particle_stays(recs) && ult_vfx_rec_ztest(recs) && ult_vfx_rec_cull(recs) == 2);
        CHECK(!ult_vfx_rec_particle_follows_pos(recs));
        recs[0x753] = 2;   // (PB-W-UFX-SOFT, claim ult.vfx.particle-follow-pos: the birth frame's axes about the emitter's place of now)
        CHECK(ult_vfx_rec_particle_stays(recs) && ult_vfx_rec_particle_follows_pos(recs));
        recs[0x753] = 3;
        CHECK(!ult_vfx_rec_particle_stays(recs) && !ult_vfx_rec_particle_follows_pos(recs));
    }
    {   // PB-W-UFX-SOFT (claim ult.vfx.soft-particle): the soft fade is 0x994 = 2 with its width at 0x5F4; the knockdown smoke's 3.0 without it is none
        unsigned char r[0xA60] = { 0 };
        const float w = 3.0F;
        memcpy(r + 0x5F4, &w, 4);
        CHECK(ult_vfx_rec_soft(r) == 0.0F);
        r[0x994] = 2;
        CHECK(ult_vfx_rec_soft(r) == 3.0F);
        r[0x994] = 1;
        CHECK(ult_vfx_rec_soft(r) == 0.0F);
    }
    {   // PB-W-UFX-SOFT2 (claim ult.vfx.stage-box-fade): custom shader 4 with switch 0x20 fades in the stage box over CSDP word 12; switch 2 (the ice
        // fragments) or no CSDP does not
        unsigned char r[0xA60] = { 0 };
        float csdp[32] = { 0 };
        csdp[12] = 1.0F;
        const unsigned int s4 = 4, f20 = 0x20, f2 = 2;
        memcpy(r + 0x924, &s4, 4);
        memcpy(r + 0x928, &f20, 4);
        CHECK(ult_vfx_rec_box_fade(r, (const unsigned char *)csdp) == 1.0F);
        CHECK(ult_vfx_rec_box_fade(r, NULL) == 0.0F);
        memcpy(r + 0x928, &f2, 4);
        CHECK(ult_vfx_rec_box_fade(r, (const unsigned char *)csdp) == 0.0F);
    }
    {   // PB-U-PTCL2 (claims ult.vfx.weapon-frame, ult.vfx.weapon-stretch): a weapon flying left has x toward the camera and z along its flight; the blaster
        // bolt's z scale on its first ticks in play (the game's 0.62, 1.25, 1.87, 2.49, 3.00, 3.00), Thunder's y scale as its bolt leaves the cloud (0.2 .. 1)
        float ax[3][3];
        ult_vfx_weapon_frame(-1.0F, ax);
        CHECK(ax[0][2] == 1.0F && ax[1][1] == 1.0F && ax[2][0] == -1.0F && ax[0][0] == 0.0F && ax[2][2] == 0.0F);
        ult_vfx_weapon_frame(1.0F, ax);
        CHECK(ax[0][2] == -1.0F && ax[2][0] == 1.0F);
        const float want[6] = { 0.62F, 1.25F, 1.87F, 2.49F, 3.0F, 3.0F };
        for (uint32_t k = 0; k < 6; k++) CHECK(fabsf(ult_vfx_bolt_stretch(k + 1) - want[k]) < 0.01F);
        CHECK(fabsf(ult_vfx_thunder_stretch(101.01F, 101.01F) - 0.2F) < 1e-5F && fabsf(ult_vfx_thunder_stretch(101.01F, 97.01F) - 0.3F) < 1e-5F);
        CHECK(ult_vfx_thunder_stretch(101.01F, 69.01F) == 1.0F && ult_vfx_thunder_stretch(101.01F, 13.01F) == 1.0F);
    }
    {   // PB-U-PTCL3 (claim ult.vfx.track-loop): a looping track runs on (age mod period) / period; PIKACHU_CHEEK's cheek1 loops colour 0 and alpha 0 over 5 frames
        unsigned char rec[0x900] = { 0 };
        CHECK(ult_vfx_track_time(rec, 0, 7.0F, 0.25F, 0.5F) == 0.25F);
        rec[0x8D8] = 1, rec[0x8D9] = 1, rec[0x8E4] = 5, rec[0x8E8] = 5;
        CHECK(fabsf(ult_vfx_track_time(rec, 0, 2.0F, 0.0F, 0.5F) - 0.4F) < 1e-6F && fabsf(ult_vfx_track_time(rec, 1, 9.0F, 0.0F, 0.5F) - 0.8F) < 1e-6F);
        CHECK(ult_vfx_track_time(rec, 0, 5.0F, 0.0F, 0.5F) == 0.0F && ult_vfx_track_time(rec, 2, 2.0F, 0.75F, 0.5F) == 0.75F);
        rec[0x8DD] = 1;   // (a random phase)
        CHECK(fabsf(ult_vfx_track_time(rec, 0, 2.0F, 0.0F, 0.5F) - 0.9F) < 1e-6F);
    }
    {   // PB-U-PTCL3 (claims ult.vfx.stripe-history, ult.vfx.stripe-spline): EDGE_FIRE1_BULLET fireline1's ribbon (life 16, 20 places kept) by the particle's age;
        // PALUTENA_WAND_LIGHT4 trace1_2's centre line between its first two points (5 divisions)
        static const unsigned age[6] = { 3, 10, 17, 18, 24, 25 }, want[6] = { 4, 11, 14, 13, 7, 6 };
        for (int k = 0; k < 6; k++) CHECK(ult_vfx_stripe_points((float)age[k], 16.0F, 20) == want[k]);
        CHECK(ult_vfx_stripe_points(15.0F, 16.0F, 20) == 16 && ult_vfx_stripe_points(31.0F, 16.0F, 20) == 0 && ult_vfx_stripe_points(40.0F, 50.0F, 20) == 20);
        CHECK(ult_vfx_stripe_points(50.0F, 50.0F, 20) == 19);
        const float p[3][3] = { { -32.31F, 4.985F, 0.5071F }, { -31.18F, 4.868F, 0.4971F }, { -26.11F, 2.042F, 0.04114F } };
        float o[16][3];
        CHECK(ult_vfx_stripe_spline(p, 3, 5, o, 16) == 13);
        CHECK(fabsf(o[1][0] + 32.17F) < 0.02F && fabsf(o[1][1] - 4.997F) < 0.01F && fabsf(o[3][0] + 31.99F) < 0.02F && fabsf(o[3][1] - 5.096F) < 0.01F);
        CHECK(fabsf(o[5][0] + 31.60F) < 0.02F && fabsf(o[5][1] - 5.044F) < 0.01F && o[6][0] == p[1][0] && o[12][1] == p[2][1]);
        // (the game's last span ends on another tangent: its #16 is (-29.48, 3.967) where this curve passes (-29.78, 4.13); every span before the last is exact)
        CHECK(fabsf(o[8][0] + 29.78F) < 0.03F && fabsf(o[8][1] - 4.127F) < 0.03F);
        CHECK(ult_vfx_stripe_spline(p, 1, 5, o, 16) == 0 && ult_vfx_stripe_spline(p, 2, 0, o, 16) == 2);
    }
    {   // PB-U-PTCL3 (claim ult.vfx.velocity-model): a ray flying up and to the right, seen from +z: y along it, x across it in the x-y plane, z toward the viewer
        const float v[3] = { 3.0F, 4.0F, 0.0F }, wz[3] = { 0.0F, 0.0F, 1.0F }, cr[3] = { 1.0F, 0.0F, 0.0F }, cu[3] = { 0.0F, 1.0F, 0.0F }, rest[3] = { 0.0F, 0.0F, 0.0F };
        float ax[3][3];
        ult_vfx_velocity_axes(v, wz, cr, cu, ax);
        CHECK(fabsf(ax[1][0] - 0.6F) < 1e-6F && fabsf(ax[1][1] - 0.8F) < 1e-6F && fabsf(ax[0][0] - 0.8F) < 1e-6F && fabsf(ax[0][1] + 0.6F) < 1e-6F && ax[0][2] == 0.0F);
        CHECK(fabsf(ax[2][2] - 1.0F) < 1e-6F);
        ult_vfx_velocity_axes(rest, wz, cr, cu, ax);   // (at rest: the camera's up and right)
        CHECK(ax[1][1] == 1.0F && ax[0][0] == 1.0F);
        ult_vfx_velocity_axes(wz, wz, cr, cu, ax);     // (straight at the viewer: the camera's right)
        CHECK(ax[1][2] == 1.0F && ax[0][0] == 1.0F);
    }
    {   // PB-U-PTCL3 (claim ult.vfx.weapon-stretch): Falco's bolt, the game's set scale on its first ticks in play and the set's place behind the bolt
        const float want[8] = { 0.410F, 0.819F, 1.228F, 1.637F, 2.045F, 2.454F, 2.863F, 3.0F };
        float back = 0.0F;
        for (uint32_t k = 0; k < 8; k++) CHECK(fabsf(ult_vfx_bolt_stretch_falco(k + 1, &back) - want[k]) < 0.002F);
        CHECK(back == 3.5F && fabsf(back * ult_vfx_bolt_stretch_falco(1, &back) - 1.43F) < 0.01F && ult_vfx_bolt_stretch_falco(20, &back) == 3.0F);
    }
    {   // PB-U-ALPHA (claim ult.vfx.refraction-emitter): word 0x910 = 1 is a refraction; 0 and 2 (the sampler warp) are drawn
        static unsigned char rec[0xA60];
        const unsigned int w[3] = { 0u, 1u, 2u };
        for (int k = 0; k < 3; k++) {
            memcpy(rec + 0x910, &w[k], 4);
            CHECK(ult_vfx_rec_refraction(rec) == (k == 1));
        }
        // PB-W-UFX-RENDER (claim ult.vfx.refraction-draw): Meta Knight's cape lineL2 (0x900 = 0x100: (2 r - 1, 2 g - 1) x a, x 25 / w) and lineL1 (0: on the
        // screen), Luigi's tornado1_f_rif (0x101: (a, a) x 25 / w)
        UltVfxRefract r;
        float uv[2];
        const unsigned int one = 1u, f100 = 0x100u, f000 = 0u, f101 = 0x101u;
        const float k2[2] = { 0.2F, 0.02F };
        memcpy(rec + 0x910, &one, 4), memcpy(rec + 0x900, &f100, 4), memcpy(rec + 0x100, k2, 8);
        CHECK(ult_vfx_rec_refract(rec, &r) && !r.alpha && r.depth);
        ult_vfx_refract_uv(&r, 1.0F, 92.6F, uv);   // (the depth of the cape's lines in sp_metaknight_cape_hit 390)
        CHECK(fabsf(uv[0] - 0.5F * 25.0F * 0.2F / 92.6F) < 1e-6F && fabsf(uv[1] - 0.5F * 25.0F * 0.02F / 92.6F) < 1e-6F);
        memcpy(rec + 0x900, &f000, 4);
        CHECK(ult_vfx_rec_refract(rec, &r) && !r.alpha && !r.depth);
        ult_vfx_refract_uv(&r, 0.5F, 92.6F, uv);
        CHECK(fabsf(uv[0] - 0.05F) < 1e-6F);
        memcpy(rec + 0x900, &f101, 4);
        CHECK(ult_vfx_rec_refract(rec, &r) && r.alpha && r.depth);
        memcpy(rec + 0x910, &f000, 4);
        CHECK(!ult_vfx_rec_refract(rec, &r));
    }
    {   // PB-W-UFX-RENDER (claim ult.vfx.child-inherit): SYS_HIT_ICE's flash2 takes 0.8 of its fragment's velocity; SYS_SLEEP's bubble_end1 its rotation and alphas
        static unsigned char rec[0xA60];
        UltVfxInherit ih;
        CHECK(!ult_vfx_rec_inherit(rec, &ih) && ih.srate == 1.0F);
        const float vr[2] = { 0.8F, 2.0F };
        rec[0x7D8] = 1, memcpy(rec + 0x7E8, vr, 8);
        CHECK(ult_vfx_rec_inherit(rec, &ih) && ih.vel && fabsf(ih.vrate - 0.8F) < 1e-6F && ih.srate == 2.0F && !ih.rot);
        memset(rec, 0, sizeof rec);
        rec[0x7DA] = rec[0x7DE] = rec[0x7DF] = rec[0x7E0] = 1;
        CHECK(ult_vfx_rec_inherit(rec, &ih) && ih.rot && ih.a0 && ih.a1 && !ih.vel && !ih.c0);
        memset(rec, 0, sizeof rec);
        rec[0x7E0] = rec[0x7E1] = rec[0x7E4] = 1;   // (the draw path, before the parent, the parent's own particles: nothing a particle takes)
        CHECK(!ult_vfx_rec_inherit(rec, &ih));
    }
    {   // PB-W-UFX-RENDER (claim ult.vfx.collision-field): ROCKMAN_SPARKSHOCK's FCOL (plane -12.5, bounce 0.8, friction 1)
        const unsigned char fcol[20] = { 0, 0, 0, 0, 0x00, 0x00, 0x48, 0xC1, 0xCD, 0xCC, 0x4C, 0x3F, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x80, 0x3F };
        const uint8_t *fld[ULT_EA_N] = { 0 };
        fld[ULT_EA_FCOL] = fcol;
        float pos[3] = { 1.0F, -13.0F, 2.0F }, vel[3] = { 0.5F, -1.0F, 0.0F };
        ult_vfx_fields(fld, pos, vel, 0, NULL, NULL, NULL);
        CHECK(pos[1] == -12.5F && fabsf(vel[1] - 0.8F) < 1e-6F && vel[0] == 0.5F && pos[0] == 1.0F);
        float p2[3] = { 0.0F, -10.0F, 0.0F }, v2[3] = { 0.0F, -1.0F, 0.0F };
        ult_vfx_fields(fld, p2, v2, 0, NULL, NULL, NULL);
        CHECK(p2[1] == -10.0F && v2[1] == -1.0F);   // (above the plane: untouched)
    }
    {   // PB-W-UFX-SPARK (claim ult.vfx.hit-contact): the game's contact point of a hit, from the fx sweep's cut hits (no random offset: the logged place IS the
        // contact), with the probe's own boxes of that record. Each case: capsule, hitbox ends (a sphere: last centre, centre), r, hurtbox ends, R, the game's place.
        static const struct { bool cap; float a0[3], a1[3], r, wa[3], wb[3], R, want[3]; } k[] = {
            // marth 1368 (sphere, r > R, still: the hurtbox's surface toward the centre)
            { false, { -8.163156F, 4.979809F, 0.07775557F }, { -8.163156F, 4.979809F, 0.07775557F }, 3.5F, { -6.564728F, 8.228321F, 0.6973009F }, { -6.590872F, 7.230321F, 0.6397499F }, 2.5F, { -7.99356F, 5.222563F, 0.1383758F } },
            // sheik 328 (sphere, r = R, still: the sphere's surface toward the hurtbox)
            { false, { -9.33327F, 8.31026F, -6.85284e-07F }, { -9.33327F, 8.31026F, -6.85284e-07F }, 2.5F, { -11.67847F, 6.174959F, -0.5881643F }, { -11.86142F, 5.406463F, -1.201305F }, 2.5F, { -11.15084F, 6.655367F, -0.455837F } },
            // kirby 2913 (a swept sphere that reaches the hurtbox only along its sweep)
            { false, { -3.641619F, 46.35155F, 0.3599309F }, { -3.64132F, 43.60445F, 0.3594657F }, 6.0F, { -9.345557F, 41.53256F, -2.008486F }, { -10.10197F, 43.38346F, -1.963701F }, 1.4F, { -8.266418F, 42.30373F, -1.560431F } },
            // koopa 2900 (capsule, the axes within both radii: the middle)
            { true, { 7.0F, 7.01026F, 0.0F }, { 7.0F, 5.01026F, 0.0F }, 2.5F, { 7.082369F, 8.351021F, 1.15824F }, { 6.800452F, 7.438594F, 0.8615931F }, 2.5F, { 6.900226F, 7.224427F, 0.4307966F } },
            // zelda 2273 (capsule, the hurt axis inside the hitbox only: the hurt axis point)
            { true, { 17.0F, 8.01026F, 6.229854e-07F }, { -3.0F, 8.01026F, -6.229854e-07F }, 4.0F, { -6.835215F, 7.237768F, 0.6355431F }, { -6.862506F, 6.239637F, 0.5808601F }, 2.5F, { -6.835215F, 7.237768F, 0.6355431F } },
            // link 319 (capsule, neither axis inside: the hurtbox's surface toward the hitbox axis)
            { true, { -3.0F, 8.01026F, -6.229854e-07F }, { 0.0F, 8.01026F, -4.360898e-07F }, 1.8F, { -6.616475F, 8.145348F, 0.6844927F }, { -6.642788F, 7.147321F, 0.6274829F }, 2.5F, { -4.161843F, 8.02842F, 0.2183364F } },
        };
        for (size_t i = 0; i < sizeof k / sizeof k[0]; i++) {
            float p[3] = { 0, 0, 0 };
            CHECK(ult_vfx_hit_contact(k[i].cap, k[i].a0, k[i].a1, k[i].r, k[i].wa, k[i].wb, k[i].R, p));
            CHECK(fabsf(p[0] - k[i].want[0]) < 1e-3F && fabsf(p[1] - k[i].want[1]) < 1e-3F && fabsf(p[2] - k[i].want[2]) < 1e-3F);
        }
        const float far0[3] = { 0, 0, 0 }, wa[3] = { 10, 0, 0 }, wb[3] = { 10, 5, 0 };
        float p[3];
        CHECK(!ult_vfx_hit_contact(false, far0, far0, 1.0F, wa, wb, 1.0F, p));   // apart: no contact
    }
    {   // the sweat (claim ult.vfx.hit-sweat): the attribute list (low words of collision_attr_normal / _cutup / _sting / _rush; not _fire / _elec / _purple)
        CHECK(ult_vfx_sweat_attr(0xa2c502b3u) && ult_vfx_sweat_attr(0x860b063au) && ult_vfx_sweat_attr(0x604c88a3u) && ult_vfx_sweat_attr(0x135c5462u));
        CHECK(!ult_vfx_sweat_attr(0u) && !ult_vfx_sweat_attr(0x9d57f593u));
        // one in bio_disp_prob on a FIGHTER_SKIN_KIND_BIO victim, none on a _KIKAI one
        int n = 0, m = 0;
        for (uint32_t d = 0; d < 400; d++) n += ult_vfx_sweat_roll(0, 4, d), m += ult_vfx_sweat_roll(1, 4, d);
        CHECK(n == 100 && m == 0);
    }
    if (!fails) printf("vfx_rules: ok\n");
    return fails ? 1 : 0;
}
