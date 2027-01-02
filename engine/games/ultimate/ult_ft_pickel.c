// ult_ft_pickel.c — Steve (pickel): his materials and tools, his four specials and his down air's anvil. His
// objects (the block, the crafting table, the TNT and pressure plate, the minecart, the anvil) are
// ult_pickel_obj.c's; ult_pickel.h has what the two share.
//
// Read from the game (research/ultimate/claims.toml ult.pickel.*; addresses are lua2cpp_pickel.nro's in
// tools/ultimate_lift.py's `status` dump, main's in its `native` dump; numbers are vl.prc's, read at run time):
//
// Materials: WorkModule ints 0x100000BD + kind; dirt..iron share material_normal_max, gold/redstone/diamond
//   their own caps (add_material_num main 0xf06570); the match starts with param_private start_material_*.
// Tools: four (sword, axe, pickaxe, shovel), each a material and a durability in the specializer's buffer
//   (main sub_f03ef0 sets all four to wood at param_durability_data_table's row 4; get_init_weapon_durability_param
//   0xf06800 picks the row (material-1 < 4 ? 4-(material-1) : 0) and the tool's column). A move's game script
//   asks for its tool (WorkModule::set_int(KIND, INT_REQUEST_HAVE_CRAFT_WEAPON_KIND)) and branches on the held
//   tool's material (get_int64(INT_HAVE_CRAFT_WEAPON_MATERIAL_KIND): the tiers' hitboxes, the punch when broken),
//   and sets FLOAT_ATTACK_DURABILITY; the attack's first contact takes that much off the tool (main sub_f0af10:
//   the hit callback reads float 0x50, then zeroes it); at 0 the tool breaks (remove_have_craft_weapon_all).
//   Mining wears the dig's tool by decrease_craft_weapon_durability (fn_61660). A KO gives wooden tools back.
// Neutral special (pre 0x91660): grounded with guard held and TABLE_RECREATE_FRAME 0 -> RECREATE_TABLE; near the
//   table with something to craft -> N2 (crafting); else mining (N1_WAIT / N1_WALK); in the air -> Create Block
//   (N3_FALL). The N1 / N3 statuses are the movement statuses with an upper-body swing (a partial motion): here the
//   movement statuses themselves carry an overlay (UltExt.pk_ov) and the swing is MotionModule's partial (ult_partial_*);
//   the walk goes either way (N1_WALK_BACK keeps the facing). The jab, tilts and neutral / up airs are the same kind of
//   variant (the ATTACK_* statuses: a sword / axe swing over the movement; claim ult.pickel.attack-swing).
//   Mining (fn_61660, fn_66620, fn_24750, fn_65620): the dig's frames = ceil(class frames x the tool's frame mul)
//   (no tool / a broken one: mining_tool_none_frame_mul), its count runs while the special is held; walking past
//   mining_keep_range from the spot starts another dig; each finished dig gives the table's next entry. In the air
//   the held special counts MINING_COUNT_TO_GENERATE_PICKELOBJECT and past count_to_generate_pickelobject turns
//   into Create Block (fn_69600).
//   Create Block (N3: fn_4d710, fn_4f270, fn_52360, fn_55120): a block in the cell under the generate offset, then
//   while the special is held another every continuous_generate_frame frames (CONTINUAL_SPECIAL_N3), each one
//   forbidding the aerial jump for forbid_jump_aerial_frame; the air speed's cap x continuous_generate_x_mul; an
//   aerial jump taken building rises x jump_speed_y_mul_continual.
//   Crafting (N2 0xf180, N2_CRAFT pre 0xf330 / fn_5d5d0, N2_SUCCESS 0xffa0): broken tools are made of the best
//   material he can pay for (fn_5e930: diamond, gold, iron, stone, wood), working ones upgraded (fn_5f400), worn
//   ones repaired (fn_5fce0); each material used costs its craft (or repair) amount once (fn_59b10); it takes
//   craft_frame_diamond / _grade_4 frames, cancellable by the ground actions.
//   The table (RECREATE_TABLE 0x7bed0, create_table 0xf052a0): re-made over Steve for one of create_table_material_*
//   (TABLE_RECREATE_FRAME 0x1f3feb8acd after); the first one drops in at table_entry_frame.
// Side special (SPECIAL_S 0x16360.., RIDE 0x174a0, DRIVE 0x17d70, JUMP 0x18c40): needs check_material_special_s_
//   generate_trolley's iron; the cart is made in front, Steve gets in over the ride motion and drives it; jumping
//   out (after the cart's PICKEL_JUMP_DISABLE_FRAME) takes speed_x_mul_on_jump of its speed and speed_y_on_jump x
//   speed_y_mul_on_jump^(jumps since landing). The cart is ult_pickel_obj.c's.
// Up special (SPECIAL_HI 0x7bc20, HI_JUMP 0x19960, HI_WAIT 0x1a4d0, HI_GLIDING 0x1aac0 / fn_25470, HI_LANDING
//   0x1c420): from the ground a jump first; the elytra opens (HI_WAIT), then glides: the firework pushes after
//   rocket_fireworks_ignition_frame, the stick pitches it between angle_upper and angle_lower, gliding_end_frame
//   frames then a helpless fall; landing slides (slide_landing_*).
// Down special (SPECIAL_LW 0x91e60, BOMB 0x1da70, PLATE 0x1e7c0, LW_WAIT 0x1f5e0): TNT for cost_generade points
//   (dirt cost_grade1 each, wood _grade2, stone _grade3, iron _grade4; check_material_special_lw_generate_bomb);
//   held, Steve walks laying redstone and the release places the pressure plate; with TNT out, the special places
//   the plate (tapped) or walks the redstone (held).
// Down air (ATTACK_AIR_LW_START 0x7aec0): with check_material_attack_air_lw_generate's iron, not within
//   attack_air_lw_interval of the last, the anvil (FORGE) drops at the script's FORGE_GENERATE_ENABLE, Steve on it.
//
// Approximations: research/ultimate/divergences.toml ult.pickel.*.
#include <stdlib.h>
#include <string.h>

#include "ult_acmd.h"
#include "ult_cmd.h"
#include "ult_fxreq.h"
#include "ult_sound.h"
#include "ult_lua.h"
#include "ult_math.h"
#include "ult_pickel.h"
#include "ult_stage.h"
#include "ult_work.h"

#define H(s) ult_h40(s)

enum { PT_GRADE_1, PT_WOOD, PT_STONE, PT_IRON, PT_COMMON, PT_N };
// the status's own work (si[], sf[])
enum { SI_MODE = 0, SI_MADE = 1, SI_FLAGS = 2, SI_FRAMES = 3, SI_FW = 4, SI_DECEL = 5, SI_GLIDE = 6, SI_MADE_AT = 8, SI_RECAST = 9, SI_LANDING = 15 };
enum { SF_ANGLE = 0, SF_SPEED = 1, SF_LIFT = 2, SF_X0 = 3, SF_Y0 = 4, SF_BLOCK_LIFT = 5 };
enum { MODE_BLOCK = 1, MODE_FAIL = 2 };
enum { PKF_FORGE = 1, PKF_FORGE_DONE = 2 };   // SI_FLAGS bits (status flags past bit 31: 0x21000021)

static f32 sn(World *w, const Entity *e, const char *n) { return ult_vl(w, e, "param_special_n", n); }
static f32 pp(World *w, const Entity *e, const char *n) { return ult_vl(w, e, "param_private", n); }
static bool held(const Entity *e, u32 bit) { return (ult_cext(e)->pad.button & bit) != 0; }
static bool cmd(const Entity *e, u32 c) { return (ult_cext(e)->pad.cmd & c) != 0; }
static void change(Entity *e, s32 s) { ult_ext(e)->next_status = s; }
static f32 lrf(const Entity *e) { return (f32)e->posture.facing; }
static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }
static f32 lerpf(f32 a, f32 b, f32 t) { return a + (b - a) * t; }

static s32 ceil_i(f32 v)
{
    s32 i = (s32)v;
    return (f32)i < v ? i + 1 : i;
}

bool ult_pickel_is(World *w, const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE && !strcmp(ult_char(w, e)->base.name, "pickel");
}

static bool pk_status(s32 s) { return s >= 0x1E0 && s < 0x21B; }
#define PK_FOLLOW_LW_END 9
static bool ov_status(s32 s);
static void ov_end(World *w, Entity *e);
static void redstone_start(World *w, Entity *e);

// --- materials -------------------------------------------------------------------------------------------

// ref: add_material_num (main 0xf06570): dirt..iron share one cap (Kirby's copy has his own, not simulated),
// the rare three have their own.
void pk_add_material(World *w, Entity *e, s32 kind, s32 n)
{
    UltExt *x = ult_ext(e);
    if (kind < 0 || kind >= PK_NMAT || n <= 0) return;
    s32 cap, have;
    if (kind <= PK_IRON) {
        cap = (s32)pp(w, e, "material_normal_max");
        have = x->pk_material[PK_DIRT] + x->pk_material[PK_WOOD] + x->pk_material[PK_STONE] + x->pk_material[PK_IRON];
    } else {
        cap = (s32)pp(w, e, kind == PK_GOLD ? "material_gold_max" : kind == PK_REDSTONE ? "material_red_stone_max" : "material_diamond_max");
        have = x->pk_material[kind];
    }
    s32 add = cap - have < n ? cap - have : n;
    if (add > 0) x->pk_material[kind] = (s16)(x->pk_material[kind] + add);
}

// ref: sub_material_num (main 0xf0dc70): at most what there is.
void pk_sub_material(Entity *e, s32 kind, s32 n)
{
    UltExt *x = ult_ext(e);
    if (kind < 0 || kind >= PK_NMAT || n <= 0) return;
    x->pk_material[kind] = (s16)(x->pk_material[kind] < n ? 0 : x->pk_material[kind] - n);
}

s32 ult_pickel_material(World *w, const Entity *e, s32 kind)
{
    return ult_pickel_is(w, e) && kind >= 0 && kind < PK_NMAT ? ult_cext(e)->pk_material[kind] : -1;
}

Entity *pk_piece_owner(World *w, const Piece *p)
{
    if (!p || p->owner < 0 || p->owner >= w->nentities) return NULL;
    Entity *o = &w->entities[p->owner];
    return o->kind == SM_KIND_FIGHTER && o->link.serial == p->owner_serial ? o : NULL;
}

// --- tools ------------------------------------------------------------------------------------------------

static const char *const kDurName[PK_NTOOL] = { "sword_durability", "axe_durability", "pick_durability", "shovel_durability" };

// ref: get_init_weapon_durability_param (main 0xf06800): param_durability_data_table's row by the material
// (wood 4, stone 3, iron 2, gold 1, diamond 0), the tool's column.
static f32 init_durability(World *w, const Entity *e, s32 tool, s32 mat)
{
    if (tool < 0 || tool >= PK_NTOOL) return 100.0F;
    u32 row = (u32)(mat - 1) < 4u ? 4u - (u32)(mat - 1) : 0u;
    return ult_vl_at(w, e, "param_durability_data_table", row, kDurName[tool]);
}

// ref: main sub_f03ef0: every tool wood, at wood's durability (the match's start and a KO).
static void tools_reset(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    for (s32 k = 0; k < PK_NTOOL; k++) {
        x->pk_tool_mat[k] = PK_WOOD;
        x->pk_tool_dur[k] = init_durability(w, e, k, PK_WOOD);
    }
    x->pk_held = -1;
    x->pk_attack_dur = 0.0F;
}

// INT_HAVE_CRAFT_WEAPON_MATERIAL_KIND: the held tool's material while it works, else none.
static s32 held_material(const UltExt *x)
{
    s32 k = x->pk_held;
    return k >= 0 && k < PK_NTOOL && x->pk_tool_dur[k] > 0.0F ? x->pk_tool_mat[k] : PK_NONE;
}

// sub_craft_weapon_durability (main 0xf0b4d0 -> sub_f04af0): down to 0, where it breaks and leaves the hand.
static void wear(Entity *e, s32 tool, f32 by)
{
    UltExt *x = ult_ext(e);
    if (tool < 0 || tool >= PK_NTOOL || by <= 0.0F || x->pk_tool_dur[tool] <= 0.0F) return;
    x->pk_tool_dur[tool] -= by;
    if (x->pk_tool_dur[tool] <= 0.0F) {
        x->pk_tool_dur[tool] = 0.0F;
        if (x->pk_held == tool) x->pk_held = -1;
    }
}

s32 ult_pickel_tool(World *w, const Entity *e, s32 tool, f32 *dur)
{
    if (!ult_pickel_is(w, e) || tool < 0 || tool >= PK_NTOOL) return -2;
    if (dur) *dur = ult_cext(e)->pk_tool_dur[tool];
    return ult_cext(e)->pk_tool_mat[tool];
}

// The attack's first contact (ult_damage.c's resolve): its FLOAT_ATTACK_DURABILITY off the held tool, once.
void ult_pickel_inflicted(World *w, Entity *e)
{
    if (!ult_pickel_is(w, e)) return;
    UltExt *x = ult_ext(e);
    if (x->pk_attack_dur > 0.0F) wear(e, x->pk_held, x->pk_attack_dur);
    x->pk_attack_dur = 0.0F;
}

static bool make_table(World *w, Entity *e);

// --- per frame -----------------------------------------------------------------------------------------------

// Every frame of Steve's (the act's start): the match's materials and tools once, his counters, the table's entry.
void ult_pickel_frame(World *w, Entity *e)
{
    if (!ult_pickel_is(w, e)) return;
    UltExt *x = ult_ext(e);
    if (!x->pk_inited) {
        static const char *const kStart[PK_NMAT] = { "start_material_grade_1_num", "start_material_wood_num", "start_material_stone_num",
                                                     "start_material_iron_num", "start_material_gold_num", "start_material_red_stone_num",
                                                     "start_material_diamond_num" };
        for (s32 k = 0; k < PK_NMAT; k++) x->pk_material[k] = (s16)pp(w, e, kStart[k]);
        tools_reset(w, e);
        x->pk_inited = 1;
        x->pk_table_piece = x->pk_tnt_piece = -1;
        x->pk_cart = x->pk_forge = SM_NO_ENTITY;
    }    if (x->pk_forbid > 0) x->pk_forbid--;
    if (x->pk_no_jump > 0) x->pk_no_jump--;
    if (x->pk_disable_craft > 0) x->pk_disable_craft--;
    if (x->pk_recreate > 0) x->pk_recreate--;
    if (x->pk_dair_forbid > 0) x->pk_dair_forbid--;
    if (e->situation == SM_GROUND) {
        x->pk_s_jumps = 0;
        x->pk_hi_used = 0;
    }
    // the first table drops in (param_private table_entry_frame) once he's in play
    // PT1222 (claim ult.pickel.table-entry): it comes as his entry ends, not table_entry_frame (240) later (that count is the replacement's, ult.pickel.table-replace):
    // the game's table is there at his last ENTRY frame (sp_pickel_steve_moves_fx 122, y + 20.01, lifetime 0) and falls from the next (19.89 at 123, on the floor at
    // 140); 240 frames later it fell wherever he then stood (sp_pickel_steve_grab_f: at his grab, 62 units from the game's).
    if (x->in_play && x->status != UST_ENTRY && x->status != UST_DEMO) {
        x->pk_frames++;
        if (x->pk_frames == 1 && x->pk_table_piece < 0)
            pk_table_spawn(w, e, e->posture.pos.x, e->posture.pos.y + ult_vl(w, e, "param_table", "entry_pos_add_y"));
    }
    // The table gone (broken, fallen out): its removal tells Steve (WEAPON pickel_table's end, main 0x3499bb0, event
    // 0x1e00509ea5), whose handler (main sub_f0bf40) sets SPECIAL_N2_TABLE_REPLASE_FRAME to table_entry_frame (240). It counts
    // down (main 0xf08330, not in hitstop) and at 0 create_table(materials, retry) makes one over him for its material
    // (wood 2, else stone 4, else iron 1), or with none sets the count to param_private 0x1de98d9201 (4) and tries again.
    // claim ult.pickel.table-replace
    if (x->pk_table_piece >= 0 && !pk_piece(w, x->pk_table_piece, x->pk_table_serial)) {
        x->pk_table_piece = -1;
        x->pk_replace = (s16)pp(w, e, "table_entry_frame");
    }
    // LANDING_HIGH_PLACE_FRAME (main 0xf09160, every frame): + 1 while the summed y speed is at or past -air_speed_y_stable,
    // else 0. The LANDING / LANDING_FALL_SPECIAL pre sets STATUS_LANDING_FLAG_HIGH_PLACE when it reached
    // landing_high_place_frame (40), which picks the fall-damage landing sound (ult_pickel_entered). claim ult.pickel.high-place
    {
        f32 sp[2];
        ult_sum_speed(e, sp);
        if (sp[1] <= -ult_fp(w, e, "air_speed_y_stable")) { if (x->pk_high_frame < 0x7fff) x->pk_high_frame++; }
        else x->pk_high_frame = 0;
    }
    if (x->pk_replace > 0 && e->fighter.hitlag <= 0 && --x->pk_replace == 0 && x->pk_table_piece < 0 && !make_table(w, e))
        x->pk_replace = (s16)pp(w, e, "0x1de98d9201");
}

static bool smash_status(s32 st) { return st >= UST_ATTACK_S4_START && st <= UST_ATTACK_HI4; }

// The revival: iron topped up to its start, wooden tools ([wiki] for the iron; main sub_f03ef0 for the tools).
void ult_pickel_status_change(World *w, Entity *e, s32 next)
{
    if (!ult_pickel_is(w, e)) return;
    UltExt *x = ult_ext(e);
    if (next == UST_REBIRTH) {
        s16 iron = (s16)pp(w, e, "start_material_iron_num");
        if (x->pk_material[PK_IRON] < iron) x->pk_material[PK_IRON] = iron;
        tools_reset(w, e);
    }
    // a launch forbids blocks for a while (forbid_generate_pickelobject_damage_fly_frame), so does letting go of a
    // ledge (forbid_generate_pickelobject_frame)
    if (next == UST_DAMAGE_FLY || next == UST_DAMAGE_FLY_ROLL) x->pk_forbid = (s16)sn(w, e, "forbid_generate_pickelobject_damage_fly_frame");
    if (x->status >= UST_CLIFF_CATCH_MOVE && x->status <= UST_CLIFF_JUMP3 && (next == UST_FALL || next == UST_FALL_AERIAL))
        x->pk_forbid = (s16)sn(w, e, "forbid_generate_pickelobject_frame");
    // the overlay rides on the movement statuses only; its swing and the tool in hand stay across them (the variants'
    // FS_KEEP_*), else a status of his own leaves the tool in hand unless its script asks again
    bool keep = x->pk_ov != PK_OV_NONE && ov_status(next);
    if (x->pk_ov != PK_OV_NONE && !keep) ov_end(w, e);
    if (x->pk_ov == PK_OV_NONE && x->part_motion >= 0 && x->part_script != 3 && !(ult_lua_owns(w, e, x->status) && ult_lua_owns(w, e, next))) ult_partial_hold(w, e, ULT_PARTIAL_HOLD);   // (a status's own partial: the f/b airs'; the interpreted statuses keep or remove it themselves: mining -> walking -> mining)
    if (next != UST_WALK) x->pk_back = 0;
    if (next != UST_JUMP_AERIAL && next != UST_SPECIAL_N) x->pk_n3_jump = 0;
    if (next == UST_PK_S_DRIVE && x->status == UST_PK_S_RIDE) {   // (the cart shows DRIVE in this very record: claim ult.pickel.cart-start)
        Entity *cart = pk_cart_of(w, e);
        if (cart) pk_cart_preview(w, cart, e);
    }
    if (next == UST_CATCH_PULL) x->pk_line = -1.0F, x->pk_line_dir[0] = x->pk_line_dir[1] = 0.0F;   // (measured at the catch)
    // a smash's start, hold and swing are three statuses of one move: the tool its start asked for stays (claim ult.pickel.smash-tool)
    bool smash_chain = smash_status(x->status) && smash_status(next) && x->pk_held >= 0;
    if (!smash_chain && (!keep || (x->pk_ov != PK_OV_MINE && x->pk_ov != PK_OV_ATTACK))) {
        x->pk_held = -1;
        x->pk_attack_dur = 0.0F;
    }
    // the glide's rotation goes with it (SPECIAL_HI_GLIDING end; SPECIAL_HI_FALL turns it back itself)
    if (next != UST_PK_HI_GLIDING && next != UST_PK_HI_FALL) x->rot[0] = x->rot[1] = x->rot[2] = 0.0F;
}

// The ground check of the tick after a block was made around Steve's feet (Create Block in the air near the floor: sp_pickel_steve_block_mined 727, y 8.25 in the cell [0, 10]): the game
// puts him on the block's top (10.01) and he lands there (N3_LANDING at 728). The move left him under the new floor; the check is told he came from above it (claim ult.pickel.block-lift).
void ult_pickel_block_lift(World *w, Entity *e)
{
    if (!ult_pickel_is(w, e)) return;
    UltExt *x = ult_ext(e);
    if (x->status != UST_SPECIAL_N || x->sf[SF_BLOCK_LIFT] <= 0.0F) return;
    if (e->posture.pos_prev.y < x->sf[SF_BLOCK_LIFT]) e->posture.pos_prev.y = x->sf[SF_BLOCK_LIFT];
    x->sf[SF_BLOCK_LIFT] = 0.0F;
}

bool ult_pickel_jump_locked(const Entity *e) { return e->game == SM_GAME_ULTIMATE && ult_cext(e)->pk_no_jump > 0; }

// --- mining ---------------------------------------------------------------------------------------------------

// The table a dig on this floor reads. Every stage simulated is a Battlefield or Final Destination form or another
// game's: the stage-common table (is_mining_material_table_normal 0xf10680), dug with the pickaxe.
static s32 dig_table(World *w, const Entity *e) { (void)w, (void)e; return PT_COMMON; }
static s32 dig_tool(s32 table) { return table == PT_GRADE_1 ? PK_SHOVEL : table == PT_WOOD ? PK_AXE : PK_PICK; }

// ref: fn_66620: the class's frames x the dig tool's mul (no tool, a broken one: mining_tool_none_frame_mul), ceil.
static s32 dig_frames(World *w, Entity *e, s32 table, s32 tool)
{
    static const char *const kFrames[PT_N] = { "mining_grade_1_frame", "mining_wood_frame", "mining_stone_frame", "mining_iron_frame",
                                               "mining_stage_common_frame" };
    static const char *const kMul[PK_NMAT] = { NULL, "mining_tool_wood_frame_mul", "mining_tool_stone_frame_mul", "mining_tool_iron_frame_mul",
                                               "mining_tool_gold_frame_mul", NULL, "mining_tool_diamond_frame_mul" };
    UltExt *x = ult_ext(e);
    s32 mat = x->pk_tool_dur[tool] > 0.0F ? x->pk_tool_mat[tool] : PK_NONE;
    f32 mul = mat >= 0 && mat < PK_NMAT && kMul[mat] ? sn(w, e, kMul[mat]) : sn(w, e, "mining_tool_none_frame_mul");
    s32 n = ceil_i(sn(w, e, kFrames[table]) * mul);
    return n > 0 ? n : 1;
}

static void dig_start(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    x->pk_dig_table = (u8)dig_table(w, e);
    x->pk_dig_tool = (u8)dig_tool(x->pk_dig_table);
    x->pk_held = (s8)x->pk_dig_tool;
    x->pk_dig_count = 0;
    x->pk_dig_len = (s16)dig_frames(w, e, x->pk_dig_table, x->pk_dig_tool);
    x->pk_dig_x = e->posture.pos.x;
    x->pk_dig_y = e->posture.pos.y;
}

// The dig's effects and sounds (claim ult.pickel.mine-fx; the game's request and sound logs of sp_pickel_mine and
// sp_pickel_steve_craft_mined, every dig of the session): each swing of the pick (the special's start, then each restart of
// the special_n1 swing, 18 frames) PICKEL_MINING_DEBRIS_SOIL at the dig's spot (mining_ray_check_length_x in front, on the
// floor) and se_pickel_special_n01_soil; each material got PICKEL_GET twice on "top" (0, 20, 0) (the game logs it from
// Steve and from a weapon of his), PICKEL_ICON_<material> at the spot, se_pickel_special_n02_<soil / wood / rock / iron> by
// the material (dirt; wood; stone and redstone; iron and gold: diamond's is not recorded, taken as iron's) and
// se_pickel_special_n_item. The stages' other ground kinds (sand, snow ...) are not modelled: soil. Cosmetic events only.
static Vec3 dig_spot(World *w, const Entity *e)
{
    const UltExt *x = ult_cext(e);
    return (Vec3){ x->pk_dig_x + sn(w, e, "mining_ray_check_length_x") * lrf(e), x->pk_dig_y, 0.0F };
}

static void pk_se(World *w, const Entity *e, const char *label)
{
    const u64 h = ult_h40(label);
    u32 ev[USE_NARGS] = { (u32)h, (u32)(h >> 32), 0, 0, 0 };
    sim_emit(w, e, ULT_EV_SE, ev, USE_NARGS);
}

static void mine_fx_swing(World *w, Entity *e)
{
    const Vec3 p = dig_spot(w, e);
    ult_fxreq_emit(w, e, UFX_REQ, UFX_F_WORLD, ult_h40("pickel_mining_debris_soil"), 0, (const f32[3]){ p.x, p.y, p.z }, NULL, 1.0F);
    pk_se(w, e, "se_pickel_special_n01_soil");
}

static void mine_fx_gain(World *w, Entity *e, s32 kind)
{
    static const char *const kIcon[PK_NMAT] = { "pickel_icon_soil", "pickel_icon_wood", "pickel_icon_stone", "pickel_icon_iron",
                                                "pickel_icon_gold", "pickel_icon_redstone", "pickel_icon_diamond" };
    static const char *const kSe[PK_NMAT] = { "se_pickel_special_n02_soil", "se_pickel_special_n02_wood", "se_pickel_special_n02_rock",
                                              "se_pickel_special_n02_iron", "se_pickel_special_n02_iron", "se_pickel_special_n02_rock",
                                              "se_pickel_special_n02_iron" };
    if (kind < 0 || kind >= PK_NMAT) return;
    const Vec3 p = dig_spot(w, e);
    for (int i = 0; i < 2; i++)
        ult_fxreq_emit(w, e, UFX_REQ, UFX_F_FOLLOW, ult_h40("pickel_get"), ult_h40("top"), (const f32[3]){ 0.0F, 20.0F, 0.0F }, NULL, 1.0F);
    ult_fxreq_emit(w, e, UFX_REQ, UFX_F_WORLD, ult_h40(kIcon[kind]), 0, (const f32[3]){ p.x, p.y, p.z }, NULL, 1.0F);
    pk_se(w, e, kSe[kind]);
    pk_se(w, e, "se_pickel_special_n_item");
}

// ref: fn_61660's finished dig: the table's next entry (get_mining_material_table_result 0xf10710; the rare-early
// draw 0x1c4b8e19e5 is 0), redstone only with more than 0x25dff2e4bf basic materials, the tool worn, the table moved
// on (wrapping at 0x15a91103da).
static void dig(World *w, Entity *e)
{
    static const char *const kTable[PT_N] = { "grade_1_table_data", "wood_table_data", "stone_table_data", "iron_table_data",
                                              "stage_common_table_data" };
    static const char *const kGet[PK_NMAT] = { "mining_grade_1_get_num", "mining_wood_get_num", "mining_stone_get_num", "mining_iron_get_num",
                                               "mining_gold_get_num", "mining_red_stone_get_num", "mining_diamond_get_num" };
    UltExt *x = ult_ext(e);
    s32 table = x->pk_dig_table < PT_N ? x->pk_dig_table : PT_COMMON;
    u32 i = x->pk_table[table];
    s32 kind = (s32)ult_vl_at(w, e, kTable[table], i, "material_kind");
    if (kind < 0 || kind >= PK_NMAT) kind = PK_DIRT;
    if (kind == PK_REDSTONE) {
        s32 basic = x->pk_material[PK_DIRT] + x->pk_material[PK_WOOD] + x->pk_material[PK_STONE] + x->pk_material[PK_IRON];
        if (basic <= (s32)ult_vl(w, e, "param_special_n", "0x25dff2e4bf")) kind = PK_NONE;
    }
    if (kind >= 0) pk_add_material(w, e, kind, (s32)sn(w, e, kGet[kind])), mine_fx_gain(w, e, kind);
    wear(e, x->pk_dig_tool, sn(w, e, "decrease_craft_weapon_durability"));
    s32 n = (s32)ult_vl(w, e, "param_special_n", "0x15a91103da");
    x->pk_table[table] = (u8)((i + 1) % (u32)(n > 0 && n <= 255 ? n : 100));
}

// A dig in progress (the standing mine and the overlay on the ground): its count, a new spot past
// mining_keep_range, the dig when the count reaches its frames.
static void dig_tick(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->pk_dig_len <= 0) dig_start(w, e);
    f32 dx = e->posture.pos.x - x->pk_dig_x, dy = e->posture.pos.y - x->pk_dig_y;
    f32 keep = sn(w, e, "mining_keep_range") * ult_fp(w, e, "scale");
    if (dx * dx + dy * dy >= keep * keep) dig_start(w, e);
    if (++x->pk_dig_count >= x->pk_dig_len) {
        dig(w, e);
        // the next dig starts where he is now: walking while he mines, each material's icon (and the next swing's debris) is 7 ahead of
        // where Steve stood when the dig before it ended (the game's request log of a 214-tick walk with the special held, 2026-12-08:
        // the icons 29.0, 26.99, 23.48, 19.97, 16.46 .. against Steve 36, 33.99, 30.48 ..); ours kept the first spot until he was
        // mining_keep_range (30) from it, so the icons stayed behind him (2026-12-08 playtest)
        dig_start(w, e);
    }
}

// The head bows while he mines (the ground's SPECIAL_N1_WAIT / WALK / WALK_BACK): toward param_private head_angle_max (60) by head_angle_intp (0.25) of what is left,
// at most head_angle_speed_max (3) degrees a frame, and back to 0 the same way out of it. The game's head box in sp_pickel_mine: 3 degrees at the first N1 record
// (341), + 3 a record to 48 at 356, then 53.1, 55.9, 57.5 .. 59.6 (0.25 of the rest); out of mining (420 WAIT) 56.6, 53.6 .. down 3 a record, the last ones 6.0, 4.5,
// 3.4. The bow is about the head's own y, forward in the swing's turned torso (the box's lean stays at 45 degrees of yaw). The native code that drives it is not
// read (FighterSpecializer_Pickel's HEAD_ANGLE floats; the stick's head_angle_min / head_angle_stick_y_min are not used here). Claim ult.pickel.mining-head.
void ult_pickel_head_update(World *w, Entity *e)
{
    if (!ult_pickel_is(w, e)) return;
    UltExt *x = ult_ext(e);
    const bool mining = e->situation == SM_GROUND && x->status >= 0x1EE && x->status <= 0x1F0;
    const f32 target = mining ? pp(w, e, "head_angle_max") : 0.0F, vmax = pp(w, e, "head_angle_speed_max");
    const f32 a = (f32)x->pk_head_angle * (1.0F / 256.0F);
    f32 d = (target - a) * pp(w, e, "head_angle_intp");
    if (d > vmax) d = vmax;
    if (d < -vmax) d = -vmax;
    f32 na = (a + d) * 256.0F;
    x->pk_head_angle = (s16)(na > 0.0F ? na + 0.5F : 0.0F);
}

// --- blocks (Create Block) --------------------------------------------------------------------------------

// The weakest material he can pay for (dirt 2, wood 2, stone 1, iron 1: param_special_n 0x2292c2e1b1, 0x1f4a111697,
// 0x20b9de6ce6, 0x1f683688e8), or none.
static s32 block_material(World *w, const Entity *e, s32 *cost)
{
    static const char *const kCost[4] = { "0x2292c2e1b1", "0x1f4a111697", "0x20b9de6ce6", "0x1f683688e8" };
    const UltExt *x = ult_cext(e);
    for (s32 k = PK_DIRT; k <= PK_IRON; k++) {
        s32 c = (s32)ult_vl(w, e, "param_special_n", kCost[k]);
        if (c <= 0) c = k < PK_STONE ? 2 : 1;
        if (x->pk_material[k] >= c) {
            *cost = c;
            return k;
        }
    }
    return PK_NONE;
}

static s32 my_blocks(World *w, const Entity *e, s32 *oldest)
{
    s32 n = 0;
    *oldest = -1;
    u32 best = 0;
    for (s32 i = 0; i < SM_MAX_PIECES; i++) {
        const Piece *p = piece_atc(w, i);
        if (!p || p->game != SM_GAME_ULTIMATE || p->kind != PK_PIECE_BLOCK || p->owner != entity_index(w, e) ||
            p->owner_serial != e->link.serial)
            continue;
        n++;
        if (*oldest < 0 || p->serial < best) *oldest = i, best = p->serial;
    }
    return n;
}

static f32 floor_div(f32 v)
{
    s32 i = (s32)v;
    if ((f32)i > v) i--;
    return (f32)i;
}

static bool seg_hits_box(Vec2 a, Vec2 b, Vec2 lo, Vec2 hi)
{
    f32 t0 = 0.0F, t1 = 1.0F;
    f32 p[2] = { a.x, a.y }, d[2] = { b.x - a.x, b.y - a.y }, l[2] = { lo.x, lo.y }, h[2] = { hi.x, hi.y };
    for (int k = 0; k < 2; k++) {
        if (d[k] == 0.0F) {
            if (p[k] < l[k] || p[k] > h[k]) return false;
            continue;
        }
        f32 u = (l[k] - p[k]) / d[k], v = (h[k] - p[k]) / d[k];
        if (u > v) { f32 s = u; u = v; v = s; }
        if (u > t0) t0 = u;
        if (v < t1) t1 = v;
        if (t0 > t1) return false;
    }
    return true;
}

// Is the cell clear of the stage (is_grid_blank's stage part, ours): no solid line of the stage (or of a piece)
// crosses it, and its centre isn't inside the stage's solid (the nearest floor or ceiling straight above it is a
// ceiling, or there is none). Drop-through floors don't count.
static bool cell_clear(World *w, Vec2 lo, Vec2 hi)
{
    Stage st = world_stage_view(w);
    Vec2 c = { 0.5F * (lo.x + hi.x), 0.5F * (lo.y + hi.y) };
    f32 best = 3.4e38F;
    s32 kind = -1;
    for (s32 l = 0; l < st.nlines; l++) {
        if (!stage_line_on(&st, l)) continue;
        u8 k = st.lines[l].kind;
        for (s32 sg = 0; sg < stage_line_nsegs(&st, l); sg++) {
            if (stage_line_flags(&st, l, sg) & SM_SURF_PASS) continue;
            Vec2 a = stage_line_vert(&st, l, sg), b = stage_line_vert(&st, l, sg + 1);
            if (seg_hits_box(a, b, lo, hi)) return false;
            if (k != SM_LINE_FLOOR && k != SM_LINE_CEIL) continue;
            f32 x0 = a.x < b.x ? a.x : b.x, x1 = a.x < b.x ? b.x : a.x;
            if (c.x < x0 || c.x > x1 || x1 == x0) continue;
            f32 y = a.y + (b.y - a.y) * (c.x - a.x) / (b.x - a.x);
            if (y > c.y && y - c.y < best) best = y - c.y, kind = k;
        }
    }
    return kind != SM_LINE_FLOOR;
}

// Inside the stage's block grid? groundconfig.prc's cell_minilen_side / _top / _bottom for the stage's form (ULT_WORD_GRID, ult_match.c) are how far a cell
// must keep inside the camera range: on Final Destination (camera -180 .. 180, -60 .. 130; insets 50 / 70 / 10) the stair of sp_pickel_steve_far2 rose to the
// row [50, 60] and went along it to the column [120, 130]; the cast over [130, 140] made nothing and he fell (914), and the tower of sp_pickel_steve_tower
// stopped at the same row. The bottom inset as recorded: sp_pickel_steve_blocklimit_bottom, the row [-50, -40] made and [-60, -50] refused (-60 + 10); every edge in _edges. Another game's stage: Battlefield's insets (40 / 60 / 30) on its camera range.
// Before, Steve could build to the blast zones (the player's report of 2026-12-30). Claim ult.pickel.block-limit
static bool cell_in_grid(World *w, Vec2 lo, Vec2 hi)
{
    // (the camera range in the stage's own units, times k into Ultimate's: world_stage is the running game's view, already in Ultimate's units
    //  here, and scaling that by k again shrank another game's stage to nothing: SSB64's Dream Land (k 1/30) took no block at all)
    const Stage *st = world_stage_for(w, (GameId)world_assets(w)->stage_game);
    if (!st || getenv("SM_ULT_NOBLOCKGRID")) return true;   // (SM_ULT_NOBLOCKGRID=1: no box, as before the limit: frontend_pieces' nine-block count)
    const u32 g = world_assets(w)->game_words[SM_GAME_ULTIMATE][ULT_WORD_GRID];
    const bool own = world_assets(w)->stage_game == SM_GAME_ULTIMATE && (g >> 24);
    const f32 side = own ? (f32)(g & 0xffu) * 0.5F : 40.0F, top = own ? (f32)((g >> 8) & 0xffu) * 0.5F : 60.0F, bottom = own ? (f32)((g >> 16) & 0xffu) * 0.5F : 30.0F;
    const f32 k = piece_k(w, SM_GAME_ULTIMATE);
    const StageRect *c = &st->camera;
    const f32 eps = 0.001F;   // (a cell edge on the limit is inside)
    return lo.x >= c->left * k + side - eps && hi.x <= c->right * k - side + eps && lo.y >= c->bottom * k + bottom - eps && hi.y <= c->top * k - top + eps;
}

// A solid piece (a block, TNT; not the table standing behind, a cart's body, a plate) in the box?
static bool solid_overlap(World *w, Vec2 lo, Vec2 hi)
{
    for (s32 i = 0; i < SM_MAX_PIECES; i++) {
        const Piece *p = piece_atc(w, i);
        if (!p || (p->flags & SM_PIECEF_NOTOP)) continue;
        Vec2 at = piece_pos(w, i, SM_GAME_ULTIMATE), sz = piece_size(w, i, SM_GAME_ULTIMATE);
        if (at.x + 0.5F * sz.x > lo.x && at.x - 0.5F * sz.x < hi.x && at.y + sz.y > lo.y && at.y < hi.y) return true;
    }
    return false;
}

// ref: N3's GENERATE_OBJECT -> fn_4f270 / fn_52360: the cell at Steve + the offset (grid_position, our anchor), blank,
// paid for; the aerial jump forbidden for forbid_jump_aerial_frame. Returns the block's slot, or -1.
static s32 make_block(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->pk_forbid > 0) return -1;
    s32 cost;
    s32 mat = block_material(w, e, &cost);
    if (mat < 0) return -1;
    f32 px = e->posture.pos.x + sn(w, e, "generate_pickelobject_offset_x") * lrf(e);
    f32 py = e->posture.pos.y + sn(w, e, "generate_pickelobject_offset_y");
    // the cells: columns centred on multiples of the cell size, rows from y 0 up (claim ult.pickel.block-cell)
    // Ultimate's own stages (the only recorded ones): the columns are [10k, 10k + 10] (Steve at x 36 made the block at 35, sp_pickel_steve_block_mined 727) and the row is the one holding
    // his feet less 7.5 even when its top is above them (at 8.25 up the game made the row [0, 10] and lifted him onto it, 727 .. 728; claim ult.pickel.block-cell2). On another game's
    // stage the first guess stays (columns centred on multiples of 10, a row moved down when its top would be above his feet: ult.pickel.block-cell)
    bool own_stage = world_assets(w)->stage_game == SM_GAME_ULTIMATE;
    f32 cx = own_stage ? floor_div(px / PK_CELL) + 0.5F : floor_div((px + 0.5F * PK_CELL) / PK_CELL), cy = floor_div(py / PK_CELL);
    if (!own_stage && (cy + 1.0F) * PK_CELL > e->posture.pos.y) cy -= 1.0F;   // (not over his feet)
    Vec2 lo = { (cx - 0.5F) * PK_CELL, cy * PK_CELL }, hi = { (cx + 0.5F) * PK_CELL, (cy + 1.0F) * PK_CELL };
    Vec2 ilo = { lo.x + 0.01F, lo.y + 0.01F }, ihi = { hi.x - 0.01F, hi.y - 0.01F };
    Vec2 clo = { lo.x + 1.0F, lo.y + 1.0F }, chi = { hi.x - 1.0F, hi.y - 1.0F };
    if (!cell_in_grid(w, lo, hi) || solid_overlap(w, ilo, ihi) || !cell_clear(w, clo, chi)) return -1;
    s32 oldest;
    if (my_blocks(w, e, &oldest) >= (s32)sn(w, e, "generate_max") && oldest >= 0) piece_destroy(w, oldest);   // LIMIT_OVER
    static const char *const kHp[4] = { "hp_grade_1", "hp_wood", "hp_stone", "hp_iron" };
    PieceDesc d;
    memset(&d, 0, sizeof d);
    d.pos = (Vec2){ cx * PK_CELL, lo.y };
    d.size = (Vec2){ PK_CELL, PK_CELL };
    d.flags = SM_PIECE_SOLID | SM_PIECEF_HITTABLE;
    d.material = SM_MAT_NORMAL;
    d.kind = PK_PIECE_BLOCK;
    d.hp = ult_vl(w, e, "param_pickelobject", kHp[mat]);
    d.words[0] = (u32)ult_vl(w, e, "param_pickelobject", "life");
    d.words[4] = (u32)mat;
    s32 slot = piece_spawn(w, entity_index(w, e), SM_GAME_ULTIMATE, &d);
    if (slot < 0) return -1;
    pk_sub_material(e, mat, cost);
    x->pk_no_jump = (s16)sn(w, e, "forbid_jump_aerial_frame");
    // a block made around his feet (the cell's top above them): the next tick's ground check puts him on its top (ult_pickel_block_lift)
    if (e->posture.pos.x >= lo.x && e->posture.pos.x <= hi.x && e->posture.pos.y >= lo.y && e->posture.pos.y < hi.y) x->sf[SF_BLOCK_LIFT] = hi.y + 0.0102595F;
    return slot;
}

// --- crafting -----------------------------------------------------------------------------------------------

static const char *const kCraftNum[PK_NMAT] = { NULL, "craft_material_num_wood", "craft_material_num_stone", "craft_material_num_iron",
                                                "craft_material_num_gold", NULL, "craft_material_num_diamond" };
static const char *const kRepairNum[PK_NMAT] = { NULL, "repair_material_num_wood", "repair_material_num_stone", "repair_material_num_iron",
                                                 "repair_material_num_gold", NULL, "repair_material_num_diamond" };
static bool craft_mat(s32 m) { return m == PK_WOOD || m == PK_STONE || m == PK_IRON || m == PK_GOLD || m == PK_DIAMOND; }   // fn_599c0
static s32 craft_cost(World *w, const Entity *e, s32 m) { return craft_mat(m) ? (s32)ult_vl(w, e, "param_craft_data_table", kCraftNum[m]) : 0; }
static s32 repair_cost(World *w, const Entity *e, s32 m) { return craft_mat(m) ? (s32)ult_vl(w, e, "param_craft_data_table", kRepairNum[m]) : 0; }
static bool affords(World *w, const Entity *e, s32 m) { return craft_mat(m) && ult_cext(e)->pk_material[m] >= craft_cost(w, e, m); }

// Is material m already being paid for in this session (fn_59b10 > 0: every tool of that material shares it)?
static bool in_plan(const s8 *st, const s8 *mat, s32 m)
{
    for (s32 k = 0; k < PK_NTOOL; k++)
        if (st[k] != PK_CRAFT_FAILURE && mat[k] == m) return true;
    return false;
}

// ref: fn_5f400: a working tool's upgrade: diamond, gold, iron, stone, the first he can pay for (or that the session
// pays for already) above what it is.
static s32 version_up(World *w, const Entity *e, s32 tool, const s8 *st, const s8 *mt)
{
    s32 t = ult_cext(e)->pk_tool_mat[tool];
    if (t == PK_DIAMOND || !craft_mat(t)) return PK_NONE;
    if (affords(w, e, PK_DIAMOND) || in_plan(st, mt, PK_DIAMOND)) return PK_DIAMOND;
    if (t == PK_GOLD) return PK_NONE;
    if (affords(w, e, PK_GOLD) || in_plan(st, mt, PK_GOLD)) return PK_GOLD;
    if (t == PK_IRON) return PK_NONE;
    if (affords(w, e, PK_IRON) || in_plan(st, mt, PK_IRON)) return PK_IRON;
    if (t == PK_STONE) return PK_NONE;
    if (affords(w, e, PK_STONE) || in_plan(st, mt, PK_STONE)) return PK_STONE;
    return PK_NONE;
}

// ref: fn_5fce0: a worn tool (durability at most param_special_n 0x15e4513976 % of new) repaired with its own
// material, if he can pay the repair (or the session pays for that material).
static s32 repair(World *w, const Entity *e, s32 tool, const s8 *st, const s8 *mt)
{
    const UltExt *x = ult_cext(e);
    s32 t = x->pk_tool_mat[tool];
    f32 pct = ult_vl(w, e, "param_special_n", "0x15e4513976");
    if (pct == 0.0F || x->pk_tool_dur[tool] <= 0.0F || !craft_mat(t)) return PK_NONE;
    if (x->pk_tool_dur[tool] > init_durability(w, e, tool, t) * pct * 0.01F) return PK_NONE;
    return x->pk_material[t] >= repair_cost(w, e, t) || in_plan(st, mt, t) ? t : PK_NONE;
}

// ref: fn_5d5d0 (N2_CRAFT's pre): broken tools made of the best affordable material (fn_5e930), then upgrades, then
// repairs. Returns whether there is anything to do; *frames the craft's length.
// (The plan goes into st / mt, the session's per-tool status and material: the status' own work or a caller's copy.)
static bool craft_plan_into(World *w, const Entity *e, s8 *st, s8 *mt, s32 *frames)
{
    const UltExt *x = ult_cext(e);
    for (s32 k = 0; k < PK_NTOOL; k++) st[k] = PK_CRAFT_FAILURE, mt[k] = PK_NONE;
    s32 best = PK_NONE;
    static const s32 kOrder[5] = { PK_DIAMOND, PK_GOLD, PK_IRON, PK_STONE, PK_WOOD };
    for (s32 i = 0; i < 5 && best < 0; i++)
        if (affords(w, e, kOrder[i])) best = kOrder[i];
    bool gen = false, ver = false, any = false;
    for (s32 k = 0; k < PK_NTOOL && best >= 0; k++)
        if (x->pk_tool_dur[k] <= 0.0F) st[k] = PK_CRAFT_GENERATE, mt[k] = (s8)best, gen = any = true;
    for (s32 k = 0; k < PK_NTOOL; k++) {
        if (st[k] != PK_CRAFT_FAILURE) continue;
        s32 m = version_up(w, e, k, st, mt);
        if (m >= 0) st[k] = PK_CRAFT_VERSION_UP, mt[k] = (s8)m, ver = any = true;
    }
    for (s32 k = 0; k < PK_NTOOL; k++) {
        if (st[k] != PK_CRAFT_FAILURE) continue;
        s32 m = repair(w, e, k, st, mt);
        if (m >= 0) st[k] = PK_CRAFT_REPAIR, mt[k] = (s8)m, any = true;
    }
    // fn_5d390: diamond in the session takes craft_frame_diamond, else craft_frame_grade_4; repairs alone take none
    bool dia = false;
    for (s32 k = 0; k < PK_NTOOL; k++) dia |= (st[k] == PK_CRAFT_GENERATE || st[k] == PK_CRAFT_VERSION_UP) && mt[k] == PK_DIAMOND;
    *frames = gen || ver ? (s32)sn(w, e, dia ? "craft_frame_diamond" : "craft_frame_grade_4") : 0;
    return any;
}

static bool craft_plan(World *w, Entity *e, s32 *frames)
{
    UltExt *x = ult_ext(e);
    return craft_plan_into(w, e, x->pk_craft_st, x->pk_craft_mat, frames);
}

// What a craft now would pay (N2_SUCCESS's payment, craft_apply, over the plan of fn_5d5d0), without changing anything:
// cost[m] for each material; false when nothing would be crafted. Read by the HUD's material gauge (presentation).
bool ult_pickel_craft_preview(World *w, const Entity *e, s32 cost[7])
{
    for (s32 m = 0; m < PK_NMAT; m++) cost[m] = 0;
    if (!ult_pickel_is(w, e)) return false;
    s8 st[PK_NTOOL], mt[PK_NTOOL];
    s32 fr = 0;
    if (!craft_plan_into(w, e, st, mt, &fr)) return false;
    for (s32 m = 0; m < PK_NMAT; m++) {
        if (!craft_mat(m)) continue;
        bool made = false, fixed = false;
        for (s32 k = 0; k < PK_NTOOL; k++) {
            if (mt[k] != m) continue;
            made |= st[k] == PK_CRAFT_GENERATE || st[k] == PK_CRAFT_VERSION_UP;
            fixed |= st[k] == PK_CRAFT_REPAIR;
        }
        cost[m] = made ? craft_cost(w, e, m) : fixed ? repair_cost(w, e, m) : 0;
    }
    return true;
}

// ref: N2_SUCCESS main 0xffa0: each crafted tool new (a repair: min(durability + new x 0x16f683c14f %, new)), each
// material paid once (fn_59b10: its craft amount when something is made of it, else its repair amount).
static void craft_apply(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 pct = ult_vl(w, e, "param_special_n", "0x16f683c14f");
    for (s32 k = 0; k < PK_NTOOL; k++) {
        s32 s = x->pk_craft_st[k], m = x->pk_craft_mat[k];
        if (s == PK_CRAFT_FAILURE || !craft_mat(m)) continue;
        f32 nd = init_durability(w, e, k, m);
        f32 d = s == PK_CRAFT_REPAIR ? (x->pk_tool_dur[k] + nd * pct * 0.01F < nd ? x->pk_tool_dur[k] + nd * pct * 0.01F : nd) : nd;
        x->pk_tool_mat[k] = (s8)m;
        x->pk_tool_dur[k] = d;
    }
    for (s32 m = 0; m < PK_NMAT; m++) {
        if (!craft_mat(m)) continue;
        bool made = false, fixed = false;
        for (s32 k = 0; k < PK_NTOOL; k++) {
            if (x->pk_craft_mat[k] != m) continue;
            made |= x->pk_craft_st[k] == PK_CRAFT_GENERATE || x->pk_craft_st[k] == PK_CRAFT_VERSION_UP;
            fixed |= x->pk_craft_st[k] == PK_CRAFT_REPAIR;
        }
        if (made) pk_sub_material(e, m, craft_cost(w, e, m));
        else if (fixed) pk_sub_material(e, m, repair_cost(w, e, m));
    }
}

// The crafting panel over his head (claim ult.pickel.craft-fx; the game's request log of sp_pickel_steve_craft_mined 687 / 725):
// N2_CRAFT's start asks PICKEL_CRAFT_GAUGE, PICKEL_CRAFT_ICON_<material> and PICKEL_CRAFT_GAUGE_MAX following "top" at
// (craft_gauge_pos_x x lr, craft_gauge_pos_y, craft_gauge_pos_z); N2_SUCCESS takes them away at craft_success_effect_frame.
// The icon is the best material the session makes (diamond, gold, iron, stone, wood). Cosmetic events only (ult_fxreq.h).
static const char *const kCraftIcon[PK_NMAT] = { NULL, "pickel_craft_icon_wood", "pickel_craft_icon_stone", "pickel_craft_icon_iron",
                                                 "pickel_craft_icon_gold", NULL, "pickel_craft_icon_diamond" };
static u64 craft_icon(const Entity *e)
{
    const UltExt *x = ult_cext(e);
    static const s32 kBest[5] = { PK_DIAMOND, PK_GOLD, PK_IRON, PK_STONE, PK_WOOD };
    for (s32 i = 0; i < 5; i++)
        for (s32 k = 0; k < PK_NTOOL; k++)
            if (x->pk_craft_st[k] != PK_CRAFT_FAILURE && x->pk_craft_mat[k] == kBest[i]) return ult_h40(kCraftIcon[kBest[i]]);
    return 0;
}

// The handle a status-code request hands back, as ult_lua_fx.c's fx_handle_of: the low 31 bits of the hash (the presentation matches a handle op on those,
// ult_vfx.c fxreq_key_is). ult_fxreq_handle's full low word missed PICKEL_CRAFT_GAUGE (0x128c843b48: bit 31 set): its kill and its fill never reached it and
// the panel stood over him after the craft until its own life ran out (the playtest of 2026-12-21, steve-fox 4).
static u32 pk_fx_handle(u64 eff)
{
    const u32 h = (u32)eff & 0x7FFFFFFFu;
    return h ? h : 1u;
}

static void craft_fx(World *w, Entity *e, bool on)
{
    const u64 icon = craft_icon(e);
    const u64 eff[3] = { ult_h40("pickel_craft_gauge"), icon, ult_h40("pickel_craft_gauge_max") };
    // (the game's request carries x x lr (-7 facing left) and its frame shows the panel on that side of him in the world; our "top" frame turns an
    // offset by the facing (claim ult.vfx.proper-joint-frame), so the request here carries x unturned: divergence ult.pickel.craft-fx-side)
    const f32 off[3] = { sn(w, e, "craft_gauge_pos_x"), sn(w, e, "craft_gauge_pos_y"), sn(w, e, "craft_gauge_pos_z") };
    for (s32 i = 0; i < 3; i++) {
        if (!eff[i]) continue;
        if (on) ult_fxreq_emit(w, e, UFX_REQ, UFX_F_FOLLOW, eff[i], ult_h40("top"), off, NULL, 1.0F);
        else ult_fxreq_emit(w, e, UFX_KILL_HANDLE, 0, pk_fx_handle(eff[i]), 0, NULL, NULL, 0.0F);
    }
}

// The gauge's fill and the full bar's flash (claim ult.pickel.craft-gauge-uv): N2_CRAFT's exec sets PICKEL_CRAFT_GAUGE's custom uv offset to
// (-(max - frame) / max, 0) every frame (max: craft_frame_diamond with a diamond tool in the session, else craft_frame_grade_4), its loop to (-1, 0) as
// it goes to SUCCESS; N2_CRAFT's start sets PICKEL_CRAFT_GAUGE_MAX's rate to 0 and N2_SUCCESS's to 1, so the white flash plays from the success.
// Cosmetic events only (ult_fxreq.h). // ref: pickel.lst SPECIAL_N2_CRAFT main / exec 0x6c9c0 / loop 0x5c570, SPECIAL_N2_SUCCESS main
static void craft_gauge_uv(World *w, Entity *e)
{
    const UltExt *x = ult_cext(e);
    bool dia = false;
    for (s32 k = 0; k < PK_NTOOL; k++) dia |= (x->pk_craft_st[k] == PK_CRAFT_GENERATE || x->pk_craft_st[k] == PK_CRAFT_VERSION_UP) && x->pk_craft_mat[k] == PK_DIAMOND;
    const f32 mx = sn(w, e, dia ? "craft_frame_diamond" : "craft_frame_grade_4");
    if (mx <= 0.0F) return;
    const f32 uv[3] = { -((mx - (f32)x->si[SI_FRAMES]) / mx), 0.0F, 0.0F };
    ult_fxreq_emit(w, e, UFX_SET_UV, 0, pk_fx_handle(ult_h40("pickel_craft_gauge")), 0, uv, NULL, 0.0F);
}
static void craft_gauge_max_rate(World *w, Entity *e, f32 rate)
{
    const f32 r[3] = { rate, 0.0F, 0.0F };
    ult_fxreq_emit(w, e, UFX_SET_RATE, 0, pk_fx_handle(ult_h40("pickel_craft_gauge_max")), 0, r, NULL, 0.0F);
}

// create_table (main 0xf052a0, sub_f055b0): one of create_table_material_* (wood, stone, iron: the first he has; gold
// and diamond cost 999), the old table broken, a new one dropping over him (the table's init, main 0x3499330: Steve +
// entry_pos_add_x x lr, + entry_pos_add_y).
static bool make_table(World *w, Entity *e)
{
    static const s32 kMat[3] = { PK_WOOD, PK_STONE, PK_IRON };
    static const char *const kNum[3] = { "create_table_material_num_wood", "create_table_material_num_stone", "create_table_material_num_iron" };
    UltExt *x = ult_ext(e);
    for (s32 i = 0; i < 3; i++) {
        s32 n = (s32)ult_vl(w, e, "param_craft_data_table", kNum[i]);
        if (n <= 0 || x->pk_material[kMat[i]] < n) continue;
        pk_sub_material(e, kMat[i], n);
        pk_table_break(w, e);
        pk_table_spawn(w, e, e->posture.pos.x + ult_vl(w, e, "param_table", "entry_pos_add_x") * lrf(e),
                       e->posture.pos.y + ult_vl(w, e, "param_table", "entry_pos_add_y"));
        return true;
    }
    return false;
}

// --- the neutral special's statuses ------------------------------------------------------------------------

// The overlay's upper-body swing (the N1 / ATTACK statuses' add_motion_partial(MOTION_PART_SET_KIND_UPPER_BODY, ..,
// set_part_animcmd_fix): the partial's game and sound scripts run in place of the movement motion's).
static void ov_swing(World *w, Entity *e, const char *motion, f32 from)
{
    ult_partial_add(w, e, H(motion), from, 1.0F, true);
    ult_ext(e)->pk_follow = 0;
}

// Mining starts (N1_WAIT / N1_WALK / N1_WALK_BACK, fn_60c70 + fn_67f30): the dig, the upper body's special_n1 swing over
// the movement status the fighter is in (WAIT standing; a walk goes on), the dig's tool in hand.
static void mine_start(World *w, Entity *e, s32 status)
{
    UltExt *x = ult_ext(e);
    if (x->pk_ov != PK_OV_MINE || x->pk_dig_len <= 0) dig_start(w, e);
    x->pk_ov = PK_OV_MINE;
    x->pk_air_count = 0;
    if (x->status != status) ult_change_status(w, e, status);
    x->pk_ov = PK_OV_MINE;
    ov_swing(w, e, "special_n1", 0.0F);
    x->pk_held = (s8)x->pk_dig_tool;
}

static void block_enter(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    ult_partial_remove(w, e);   // (a swing or a dig's: N3_FALL's own motion now)
    s32 cost;
    bool can = block_material(w, e, &cost) >= 0 && x->pk_forbid == 0;
    x->si[SI_MODE] = can ? MODE_BLOCK : MODE_FAIL;
    x->si[SI_MADE] = 0;
    x->si[SI_RECAST] = 0;
    x->pk_ov = PK_OV_BUILD;
    x->pk_build_count = 0;
    ult_change_kinetic(w, e, 0);   // FALL: gravity and air control go on (the game's N3_FALL is type 11 with these energies, 758; kinetic_type is set aside in the window)
    if (e->situation != SM_GROUND) {   // the air cast (claim ult.pickel.block-air-speed, sp_pickel_steve_blockedge 724 .. 730): the control speed x continuous_generate_x_mul (0.77 -> 0.5852), braking 0.01 a tick
        // (the air brake 0.0075 before). ref: lua2cpp_pickel fn_55120 (N3_FALL main loop, the status change's record): a rising gravity speed x param_special_n 0x1ccfc20699 (0.75)
        // only out of JUMP_AERIAL (or FLY): 0.1998 -> 0.14987 in blockedge; out of the ground JUMP or its squat the speed is kept (sp_pickel_steve_blocklimit_top 347, 397: 1.0546 and
        // 1.1482 as the jump's own). Before, every rising cast was slowed and the tower of blocklimit_top fell short from its first block. A falling cast is left alone (sp_pickel_steve_block 366)
        UltEnergy *c = &x->en[ULT_KE_CONTROL], *g = &x->en[ULT_KE_GRAVITY];
        x->en[ULT_KE_STOP].speed[0] = c->speed[0];   // (the stop energy keeps the old speed, off: the trace's vel.stop 0.77)
        // (fn_55120: the control speed x the mul only when it is past the capped stable speed, and the cap is the control's limit from then on: air_speed_x_stable 0.86
        // x 0.76 = 0.6536, sp_pickel_steve_blocklimit_side 348, the stick held on after the cast; before, the speed went on up to 0.86)
        const f32 xmul = sn(w, e, "continuous_generate_x_mul"), cap = c->stable[0] * xmul;
        if (cap < sm_absf(c->speed[0])) c->speed[0] *= xmul;
        c->limit[0] = cap;
        f32 br = ult_vl(w, e, "param_special_n", "start_brake_x_air");
        c->brake[0] = br != 0.0F ? br : c->add_x;
        // (out of the family's own N3_JUMP_AERIAL, already x 0.8, no further x 0.75: sp_pickel_pt1221_tower 323)
        if (g->speed[1] > 0.0F && ((x->prev_status == UST_JUMP_AERIAL && !x->pk_n3_jump) || x->prev_status == UST_FLY)) g->speed[1] *= ult_vl(w, e, "param_special_n", "0x1ccfc20699");
    }
    // N3_FALL plays the plain fall motion (sp_pickel_steve_block_mined 724: 0x4fb50df0c, 29 frames) and the block's swing is the upper body's partial, started at its frame 1 in the
    // record of the status change (claim ult.pickel.block-fall)
    // (N3_FALL main 0x14a20: status_FallSub only when the status before the special (IW_INT_S_ATTACK_PREV) is not FALL; out of a FALL its fall motion goes on at its frame:
    // sp_pickel_steve_blocklimit_bottom 303, frame 1 the record after the FALL's 0)
    if (!(x->prev_status == UST_FALL && x->motion >= 0 && x->motion == ult_motion_index(ult_char(w, e), H("fall")))) ult_change_motion(w, e, H("fall"), 0.0F, 1.0F);
    ov_swing(w, e, can ? "special_n3" : "special_n3_failure", 1.0F);
}

// Whether the fighter stands holding the special on the block he made (N3_WAIT): a block that dies in that record is made again by the held special's next cast, so the cell is never empty
// (sp_pickel_steve_blockhold_800 / blockhold 792 .. 857; claim ult.pickel.block-hold)
bool ult_pickel_block_held(const Entity *e)
{
    const UltExt *x = ult_cext(e);
    return x->status == UST_SPECIAL_N && x->si[SI_MODE] == MODE_BLOCK && x->si[SI_LANDING] == 2 && held(e, 0x2);
}

// The held cast made the block again (its HP ran out): its 12-record swing (special_n3 as the first cast's) keeps the status from the release for that long (blockhold_800: release 800, WAIT 804 = 792 + 12)
void ult_pickel_block_recast(World *w, Entity *e) { ult_ext(e)->si[SI_RECAST] = (s32)w->tick; }

static void block_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (e->situation == SM_GROUND) {   // N3_LANDING: special_n3_landing for its 15 frames, then Wait (sp_pickel_steve_block_mined 728 .. 742)
        // the refused block (no block made) lands in LANDING_ATTACK_AIR (23) with landing_light, 15 records (377 .. 391), Wait from the next (sp_pickel_steve_block; claim ult.pickel.block-fail)
        bool fail = x->si[SI_MODE] == MODE_FAIL || x->si[SI_MADE] == 2;   // (SI_MADE 2: the block was refused, the cell not clear)
        if (!x->si[SI_LANDING]) {   // (the status stays SPECIAL_N here; the game's is N3_LANDING, an overlay id: ult.pickel.overlay-ids)
            x->si[SI_LANDING] = 1;
            ult_change_kinetic(w, e, fail ? 16 : 6);   // GROUND_STOP (the landing: the gravity energy off, 728); the refused block's LANDING_ATTACK_AIR runs type 16 (energies 753, sp_pickel_steve_block 377)
            ult_change_motion(w, e, fail ? H("landing_light") : H("special_n3_landing"), 0.0F, 1.0F);
        } else if (x->si[SI_LANDING] == 2) {   // N3_WAIT (508): the special still held on the block, the wait motion until it is let go (sp_pickel_steve_blockhold 743 .. 843, WAIT at 844)
            if (!held(e, 0x2) && (s32)w->tick >= x->si[SI_RECAST] + 12) change(e, UST_WAIT);
        } else if ((!fail && x->si[SI_MADE] == 1 ? (f32)(x->status_frame - x->si[SI_MADE_AT]) >= (held(e, 0x2) ? 15.5F : 14.5F) : x->frame >= (fail || held(e, 0x2) ? 14.5F : 13.5F)) || x->motion_ended) {   // (a made block: the status ends 15 records after the block's (18 from a cast on the way down, 19 for a rising one: sp_pickel_steve_blockedge 743; claim ult.pickel.block-landing-end))   // (Wait from the record whose motion would show frame 14: 14 records, 728 .. 741; 15 with the special held: 728 .. 742)
            if (!fail && held(e, 0x2)) {
                x->si[SI_LANDING] = 2;
                ult_change_motion(w, e, H("wait"), 0.0F, 1.0F);
            } else {
                change(e, UST_WAIT);
            }
        }
        return;
    }
    // game_specialn3 (the upper body's special_n3, started at its frame 1): GENERATE_OBJECT_FALL at frame 4 (taken when falling faster than 0x2ab06c21c6), GENERATE_OBJECT at 6;
    // the block of sp_pickel_steve_block_mined is in the record whose status_frame is 3
    bool fall = x->status_frame >= 3, gen = x->status_frame >= 5;
    f32 s[2];
    ult_sum_speed(e, s);
    const s16 no_jump = x->pk_no_jump;
    bool made_now = false;
    if (x->si[SI_MODE] == MODE_BLOCK && !x->si[SI_MADE] && (gen || (fall && s[1] < -ult_vl(w, e, "param_special_n", "0x2ab06c21c6")))) {
        x->si[SI_MADE] = 1;
        x->si[SI_MADE_AT] = x->status_frame;
        if (make_block(w, e) < 0) x->si[SI_MADE] = 2;
        made_now = true;
    }
    // the N3 air statuses' groups (fn_53a20, fn_54380): the ledge, the specials, aerials, the aerial jump
    // (the block of this record does not lock the jump of this record: the status' transition checks come first in the game, sp_pickel_pt1221_tower 317: the block made and
    // N3_JUMP_AERIAL taken in the same record; the lock stands from the next. Before, a jump pressed with the block was lost and the tower was one block short: the playtest
    // of 2026-12-21, steve-fox 3; claim ult.pickel.block-jump-order)
    if (x->si[SI_MADE] || x->si[SI_MODE] == MODE_FAIL) {
        const s16 lock = x->pk_no_jump;
        if (made_now) x->pk_no_jump = no_jump;
        // ref: lua2cpp_pickel N3_FALL main loop 0x55ad0: once the special_n3 swing reaches its cancel frame (fn_4dca0: the motion list's 12; the swing starts at frame 1
        // in the status's first record, so its frame is status_frame + 1) and the special is not being held on (no CONTINUAL_SPECIAL_N3), the common air checks
        // (sub_air_check_fall_common) run ahead of the N3 family's own, and the block's forbid_jump_aerial_frame (IW_INT_FORBID_JUMP_AERIAL_COUNT, which only fn_54380's N3
        // jump terms read) does not hold them: a jump pressed after the block is taken at that frame as a plain JUMP_AERIAL (sp_pickel_steve_blocklimit_top 358, and Eden's
        // variants with the jump pressed 6 or 2 records before it, the special pressed again or not; claim ult.pickel.block-jump-cancel). Before, the lock held it for 20
        // records and the jump was lost. (The status frame, not our partial's: the overlay's swing gives way to the hold pose once the special is let go, ov_end.)
        const UltMotionDef *sw = ult_motion_def(w, e, ult_motion_index(ult_char(w, e), H(x->si[SI_MODE] == MODE_FAIL ? "special_n3_failure" : "special_n3")));
        const bool at_cancel = x->pk_ov != PK_OV_BUILD && sw && sw->cancel_frame > 0 && x->status_frame + 1 >= (s32)sw->cancel_frame;
        if (at_cancel) x->pk_no_jump = 0;
        // (fn_54380 takes TT_CONT_SPECIAL_N away every record: before the cancel frame N3_FALL's own checks take no special; from it the common checks do, a new cast:
        // sp_pickel_pt1221_tower 334, the game's N3_FALL again with no block, the cell under him taken; divergence ult.pickel.tower-extra-block)
        const u32 cmds = x->pad.cmd;
        if (!at_cancel) x->pad.cmd &= ~(u32)ULT_CMD_SPECIAL_N;
        const bool took = ult_air_checks(w, e);
        if (!took) x->pad.cmd = cmds;
        // (a jump before the cancel frame is fn_54380's N3_JUMP_AERIAL, its speed x jump_speed_y_mul_continual: sp_pickel_pt1221_tower 317, 1.8098 -> 1.4479; after it the common one's)
        if (took && x->next_status == UST_JUMP_AERIAL) x->pk_n3_jump = !at_cancel;
        x->pk_no_jump = lock;
        if (took) return;
        // (fn_4e300(S_FALL): the swing over, no CONTINUAL_SPECIAL_N3, N3_FALL gives way to FALL, which lands as a plain fall: sp_pickel_steve_blocklimit_edges 401, the refused
        // cast's FALL 18 records on and its LANDING at 443; _bottom 481 for a made block. Before, the status stayed and landed as the cast (landing_light))
        if (x->pk_ov != PK_OV_BUILD && sw && sw->end > 0.0F && (f32)(x->status_frame + 1) >= sw->end) { change(e, UST_FALL); return; }
    }
    if (x->motion_ended) change(e, UST_FALL);
}

// ref: N2's loop 0x601a0 and N2_CRAFT's 0x5c570
static void craft_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (e->situation != SM_GROUND) { change(e, UST_FALL); return; }
    if (!pk_table_near(w, e)) { change(e, UST_WAIT); return; }   // fn_5cf60: the table gone
    if (x->status == UST_PK_N2) {
        if (x->motion_ended) change(e, UST_PK_N2_CRAFT);
        return;
    }
    // N2_CRAFT: the ground actions cancel it; mashing the special takes sub_craft_frame_* off (0 in the data)
    if (x->pad.trigger & 0x2) {
        bool dia = false;
        for (s32 k = 0; k < PK_NTOOL; k++) dia |= x->pk_craft_mat[k] == PK_DIAMOND && x->pk_craft_st[k] != PK_CRAFT_REPAIR;
        x->si[SI_FRAMES] -= (s32)sn(w, e, dia ? "sub_craft_frame_diamond" : "sub_craft_frame_grade_4");
    }
    if (ult_ground_checks(w, e)) return;
    if (x->si[SI_FRAMES] <= 0) {
        const f32 full[3] = { -1.0F, 0.0F, 0.0F };   // (the loop's set_custom_uv_offset(-1, 0) as it goes to SUCCESS)
        ult_fxreq_emit(w, e, UFX_SET_UV, 0, pk_fx_handle(ult_h40("pickel_craft_gauge")), 0, full, NULL, 0.0F);
        change(e, UST_PK_N2_SUCCESS);
    }
    else if (x->motion_ended) ult_change_motion(w, e, H("special_n2"), 0.0F, 1.0F);
}

// --- side special: the minecart ---------------------------------------------------------------------------

static void s_enter(World *w, Entity *e)
{
    // pre 0x16360: a cart out, or no iron (check_material_special_s_generate_trolley) -> SPECIAL_S_FAILED
    UltExt *x = ult_ext(e);
    s32 need = (s32)ult_vl(w, e, "param_special_s", "0x1d09633b0f");
    if (pk_cart_of(w, e) || x->pk_material[PK_IRON] < (need > 0 ? need : 1)) {
        ult_change_status(w, e, UST_PK_S_FAILED);
        return;
    }
    ult_change_kinetic(w, e, 54);   // RESET, the stop energy
    ult_change_motion(w, e, H(e->situation == SM_GROUND ? "special_s_start" : "special_air_s_start"), 0.0F, 1.0F);
}

static void s_ride_enter(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    ult_change_kinetic(w, e, 54);
    ult_change_motion(w, e, H(e->situation == SM_GROUND ? "special_s_ride" : "special_air_s_ride"), 0.0F, 1.0F);
    Entity *cart = ult_article_generate(w, e, ULT_PICKEL_ARTICLE_TROLLEY);
    if (!cart) { ult_request_status(e, UST_FALL); return; }
    x->pk_cart = entity_handle(w, cart);
    s32 need = (s32)ult_vl(w, e, "param_special_s", "0x1d09633b0f");
    pk_sub_material(e, PK_IRON, need > 0 ? need : 1);
    x->sf[SF_X0] = e->posture.pos.x, x->sf[SF_Y0] = e->posture.pos.y;
}

// RIDE's loop 0x4a720: over the motion's remaining frames into the cart (its position), then DRIVE.
static void s_ride_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    Entity *cart = pk_cart_of(w, e);
    if (!cart) { change(e, e->situation == SM_GROUND ? UST_WAIT : UST_FALL); return; }
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    f32 left = m ? m->end - x->frame : 0.0F;
    if (x->motion_ended || left <= 0.0F) {
        change(e, UST_PK_S_DRIVE);
        return;
    }
    e->posture.pos.x += (cart->posture.pos.x - e->posture.pos.x) / left;
    e->posture.pos.y += (cart->posture.pos.y - e->posture.pos.y) / left;
}

static void s_drive_enter(World *w, Entity *e)
{
    ult_change_kinetic(w, e, 54);
    ult_change_motion(w, e, H("special_s_drive"), 0.0F, 1.0F);
    (void)w;
}

// DRIVE's loop 0x4a150: off the cart -> fall; the jump (the cart's PICKEL_JUMP_DISABLE_FRAME over) -> SPECIAL_S_JUMP.
// The cart places him (ult_pickel_obj.c).
static void s_drive_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    Entity *cart = pk_cart_of(w, e);
    if (cart && ult_cart(cart)->status == 0) return;   // (the cart takes him on its next frame)
    if (!cart || ult_cart(cart)->pkw[0] != entity_handle(w, e)) { change(e, UST_FALL); return; }
    if (pk_cart_jump_ready(cart) && (cmd(e, ULT_CMD_JUMP_BUTTON) || cmd(e, ULT_CMD_JUMP))) { change(e, UST_PK_S_JUMP); return; }
    if (x->motion_ended) ult_change_motion(w, e, H("special_s_drive"), 0.0F, 1.0F);
}

// SPECIAL_S_JUMP main 0x18c40: the cart's speed x speed_x_mul_on_jump, speed_y_on_jump x speed_y_mul_on_jump^n (n:
// the jumps out of carts since he landed), the cart driving on empty.
static void s_jump_enter(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    Entity *cart = pk_cart_of(w, e);
    f32 vx = cart ? pk_cart_speed(cart) : 0.0F;
    if (cart) pk_cart_leave(w, cart);
    ult_set_situation(w, e, SM_AIR);
    ult_change_kinetic(w, e, 0);   // FALL
    ult_change_motion(w, e, H("special_s_jump"), 0.0F, 1.0F);
    f32 my = 1.0F, mul = ult_vl(w, e, "param_special_s", "speed_y_mul_on_jump");
    for (u32 i = 0; i < x->pk_s_jumps; i++) my *= mul;
    x->pk_s_jumps++;
    x->en[ULT_KE_CONTROL].speed[0] = vx * ult_vl(w, e, "param_special_s", "speed_x_mul_on_jump");
    x->en[ULT_KE_GRAVITY].speed[1] = ult_vl(w, e, "param_special_s", "speed_y_on_jump") * my;
}

static void s_jump_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (e->situation == SM_GROUND) { change(e, UST_LANDING_LIGHT); return; }
    if (ult_cliff_check(w, e)) return;
    if (ult_sflag(x, 0x0F) || x->status_frame >= 5) {   // game_specialsjump: CHANGE_STATUS_FALL at frame 5
        // (the loop @49e40 uses up the jump and side special commands first: the press that jumped out is no double jump in FALL, which had stopped
        // him dead in the air, the cart's speed lost; claim ult.pickel.cart-jump-out)
        ult_cmd_clear_flag(w, e, 0, 0x200000u | 0x100000u | 0x2000u);
        change(e, UST_FALL);
    }
}

static void s_failed_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->motion_ended) change(e, e->situation == SM_GROUND ? UST_WAIT : UST_FALL);
}

// --- up special: the elytra -------------------------------------------------------------------------------

// HI_JUMP's pre (0x19560): KINETIC_TYPE_AIR_STOP with the gravity energy launched at param 0x11882a5471 (2.0) and slowed by air_accel_y x 0x154540af28 (1.5) a tick, no jump used
// (the game: vel.gravity 2.0, 1.895, 1.79 .. 1.475 over the five ticks, jumps_used 0; the hand port's JUMP launched at 3.48; claim ult.pickel.hi-jump)
static void hi_jump_kinetic(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 sp[2];
    ult_sum_speed(e, sp);
    ult_change_kinetic(w, e, 11);
    ult_energy_enable(e, ULT_KE_STOP, false);   // (the pre turns the stop energy off and the stick's air control on: energies 758 = gravity, control; vel.control -0.425 with the stick left, sp_pickel_steve_elytra 391)
    ult_energy_reset(w, e, ULT_KE_CONTROL, 0, sp[0], 0.0F);
    ult_energy_enable(e, ULT_KE_CONTROL, true);
    x->en[ULT_KE_GRAVITY].speed[1] = ult_vl(w, e, "param_special_hi", "0x11882a5471");
    x->en[ULT_KE_GRAVITY].accel[1] = -ult_fp(w, e, "air_accel_y") * ult_vl(w, e, "param_special_hi", "0x154540af28");
}

static void hi_wait_enter(World *w, Entity *e, bool from_jump)
{
    // HI_WAIT main 0x1a4d0: the stop energy forward (0x1385bf2219 / from the jump 0x1aaefec007, accelerating by
    // 0x1371ef7bd3 / 0x1adc0517c6), the fall nearly stopped (gravity x 0x16019a0dcc, its speed x 0x165340c5df; from the
    // jump x 0x1dcae5da1e and 0x1dc3296045), the jumps given back after the glide
    UltExt *x = ult_ext(e);
    f32 s[2];
    ult_sum_speed(e, s);
    ult_change_kinetic(w, e, 53);   // UNIQ: the status moves him (sf)
    ult_energy_enable(e, ULT_KE_GRAVITY, false);   // (the jump's gravity energy, type 11, is done: the status carries its speed)
    x->en[ULT_KE_GRAVITY].speed[1] = 0.0F;
    ult_change_motion(w, e, H("special_air_hi_start"), 0.0F, 1.0F);
    x->sf[SF_X0] = ult_vl(w, e, "param_special_hi", from_jump ? "0x1aaefec007" : "0x1385bf2219");
    x->sf[SF_Y0] = s[1] * ult_vl(w, e, "param_special_hi", from_jump ? "0x1dc3296045" : "0x165340c5df");
    x->sf[SF_SPEED] = ult_vl(w, e, "param_special_hi", from_jump ? "0x1adc0517c6" : "0x1371ef7bd3");
    x->sf[SF_LIFT] = ult_fp(w, e, "air_accel_y") * ult_vl(w, e, "param_special_hi", from_jump ? "0x1dcae5da1e" : "0x16019a0dcc");
    x->pk_hi_jumps = (u8)x->jump_count;
    x->jump_count = 0;   // (HI_WAIT's main: the jumps are given back for the glide, jumps_used 0 from the wings opening to the glide's end, then what it was: sp_pickel_steve_elytra 396 .. 448)
    x->pk_hi_used = 1;
    x->pk_turn_frame = (s16)ult_vl(w, e, "param_special_hi", "gliding_turn_frame");
    x->pk_turn_time = -1.0F;
}

// fn_44d60: the glide's turn round. The stick against the facing (from HI_WAIT on, or in GLIDING's first
// gliding_turn_frame frames while pitched up past gliding_turn_angle) turns the model about its y over
// gliding_turn_speed frames (-180 x an ease in-out x lr), then the facing flips (the stop energy with it).
static void glide_turn(World *w, Entity *e, bool start_ok)
{
    UltExt *x = ult_ext(e);
    if (x->pk_turn_time < 0.0F) {
        if (!start_ok || x->pad.stick[0] * lrf(e) > -0.1F) return;
        x->pk_turn_time = 0.0F;
    }
    s32 n = (s32)ult_vl(w, e, "param_special_hi", "gliding_turn_speed");
    x->pk_turn_time += 1.0F / (f32)(n > 1 ? n : 1);
    if (x->pk_turn_time >= 1.0F) {
        e->posture.facing = -e->posture.facing;
        x->pk_turn_time = -1.0F;
        x->rot[1] = 0.0F;
        return;
    }
    f32 t = x->pk_turn_time / 0.5F, k = t < 1.0F ? 0.5F * t * t : -0.5F * ((t - 1.0F) * (t - 3.0F) - 1.0F);
    x->rot[1] = -180.0F * k * lrf(e);
}

static void hi_wait_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (ult_cliff_check(w, e)) return;
    glide_turn(w, e, true);
    f32 cap = ult_vl(w, e, "param_special_hi", "glide_speed_v");
    // (the wings' first tick keeps the speeds the jump left and sets the stop energy's x: sp_pickel_down 646 stop (-0.15, 0), the position unmoved in x; from the next tick the speed grows)
    if (x->status_frame > 0) {
        x->sf[SF_X0] += x->sf[SF_SPEED];
        if (x->sf[SF_X0] > cap) x->sf[SF_X0] = cap;
        x->sf[SF_Y0] -= x->sf[SF_LIFT];
        e->posture.pos.x += x->sf[SF_X0] * lrf(e);
        e->posture.pos.y += x->sf[SF_Y0];
    }
    e->kin.ch[KIN_SELF] = v3(x->sf[SF_X0] * lrf(e), x->sf[SF_Y0], 0.0F);
    x->pk_glide_v[0] = x->sf[SF_X0], x->pk_glide_v[1] = x->sf[SF_Y0];   // (the stop energy's speed, into GLIDING)
    if (x->motion_ended) change(e, UST_PK_HI_GLIDING);
}

static void hi_gliding_enter(World *w, Entity *e)
{
    // GLIDING main 0x1aac0: pitched -45 (nose up: Posture.set_rot(-45, ..)), the lift gliding_lift, gliding_end_frame
    // frames; the stop energy's speed carried in from HI_WAIT
    UltExt *x = ult_ext(e);
    f32 vx = sm_absf(x->pk_glide_v[0]), vy = x->pk_glide_v[1];
    ult_change_kinetic(w, e, 53);
    ult_change_motion(w, e, H("special_air_hi"), 0.0F, 1.0F);
    x->sf[SF_ANGLE] = -45.0F;
    x->rot[0] = -45.0F;
    x->sf[SF_X0] = vx, x->sf[SF_Y0] = vy;
    x->sf[SF_SPEED] = sm_sqrtf(vx * vx + vy * vy);
    x->sf[SF_LIFT] = ult_vl(w, e, "param_special_hi", "gliding_lift");
    x->si[SI_GLIDE] = (s32)ult_vl(w, e, "param_special_hi", "gliding_end_frame");
    x->si[SI_FW] = 0;
    x->si[SI_DECEL] = 0;
}

static f32 hp_hi(World *w, const Entity *e, const char *n) { return ult_vl(w, e, "param_special_hi", n); }

// The glide (fn_25470, simplified; divergence ult.pickel.glide-approx): a speed along the pitch. The firework drives
// it up to fireworks_speed for rocket_fireworks_accel_frame frames; else it settles to the glide speed of the pitch
// (glide_speed_h level .. _v vertical) at glide_decel_*, and gravity (gravity_h .. _v, plus angle_upper_accel diving)
// speeds a dive and slows a climb. The stick pitches it (angle_upper_min..max a frame pulling up, angle_lower_min..max
// diving, within angle_upper / angle_lower); let go the pitch eases (angle_ratio_max a frame at most) to a shallow
// glide (ours: 10 degrees down), and a stalled one noses down (angle_free). The fall stays under the stable fall speed
// blended to the glide speed by the dive.
#define GLIDE_REST 10.0F
static void glide_step(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 a = x->sf[SF_ANGLE], s = x->sf[SF_SPEED];
    f32 t = sm_absf(a) / 90.0F;
    // fireworks: lit at rocket_fireworks_ignition_frame (once), pushing for _accel_frame frames
    if (!(x->si[SI_FLAGS] & 4) && (s32)x->status_frame >= (s32)hp_hi(w, e, "rocket_fireworks_ignition_frame")) {
        x->si[SI_FLAGS] |= 4;
        x->si[SI_FW] = (s32)hp_hi(w, e, "rocket_fireworks_accel_frame");
        x->si[SI_DECEL] = (s32)hp_hi(w, e, "rocket_fireworks_decel_frame");
    }
    if (x->si[SI_FW] > 0) {
        f32 top = lerpf(hp_hi(w, e, "fireworks_speed_h"), hp_hi(w, e, "fireworks_speed_v"), t);
        s += lerpf(hp_hi(w, e, "fireworks_accel_h"), hp_hi(w, e, "fireworks_accel_v"), t);
        if (s > top) s = top;
        x->si[SI_FW]--;
    } else {
        f32 g = lerpf(hp_hi(w, e, "glide_speed_h"), hp_hi(w, e, "glide_speed_v"), t);
        f32 dec = lerpf(hp_hi(w, e, "glide_decel_h"), hp_hi(w, e, "glide_decel_v"), t);
        if (s > g) s = s - dec > g ? s - dec : g;
        else if (a >= 0.0F) s = s + dec < g ? s + dec : g;   // (a level glide or a dive keeps its speed up)
        if (x->si[SI_DECEL] > 0) x->si[SI_DECEL]--;
    }
    // gravity along the path
    f32 grav = lerpf(hp_hi(w, e, "gravity_h"), hp_hi(w, e, "gravity_v"), t);
    if (a > 0.0F) grav += hp_hi(w, e, "angle_upper_accel") * (a / -hp_hi(w, e, "angle_lower"));
    f32 sa, ca;
    ult_sincos(a * (ULT_PI / 180.0F), &sa, &ca);
    s += grav * sa;
    if (s < 0.0F) s = 0.0F;
    // the stick's pitch
    f32 up = hp_hi(w, e, "angle_upper"), lo = hp_hi(w, e, "angle_lower");
    f32 sy = x->pad.stick[1], imin = hp_hi(w, e, "stick_input_min"), imax = hp_hi(w, e, "stick_input_max");
    if (sm_absf(sy) >= imin) {
        f32 k = imax > imin ? clampf((sm_absf(sy) - imin) / (imax - imin), 0.0F, 1.0F) : 1.0F;
        f32 rate = sy > 0.0F ? lerpf(hp_hi(w, e, "angle_upper_min"), hp_hi(w, e, "angle_upper_max"), k) * hp_hi(w, e, "control_upper")
                             : lerpf(hp_hi(w, e, "angle_lower_min"), hp_hi(w, e, "angle_lower_max"), k) * hp_hi(w, e, "control_lower") * 2.0F;
        a += sy > 0.0F ? -rate : rate;
    } else if (s <= hp_hi(w, e, "lower_speed") + 0.05F && x->si[SI_FW] <= 0 && (x->si[SI_FLAGS] & 4)) {
        a += hp_hi(w, e, "angle_free");   // stalled: the nose drops
    } else {
        f32 r = hp_hi(w, e, "angle_ratio_max");
        a += clampf((GLIDE_REST - a) * (1.0F - hp_hi(w, e, "angle_ratio")), -r, r);
    }
    a = clampf(a, -up, -lo);
    ult_sincos(a * (ULT_PI / 180.0F), &sa, &ca);
    f32 vx = s * ca, vy = -s * sa;
    // the fall's cap: the stable fall speed, toward the glide speed as the dive steepens
    f32 cap = lerpf(ult_fp(w, e, "air_speed_y_stable"), lerpf(hp_hi(w, e, "glide_speed_h"), hp_hi(w, e, "glide_speed_v"), t),
                    (a > 0.0F ? a : 0.0F) / -lo);
    if (vy < -cap) vy = -cap;
    x->sf[SF_ANGLE] = a;
    x->sf[SF_SPEED] = s;
    x->sf[SF_X0] = vx;
    x->sf[SF_Y0] = vy;
}

static void hi_gliding_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (ult_cliff_check(w, e)) return;
    // GLIDING exec 0x21980: gliding_end_frame over -> SPECIAL_HI_FALL_SPECIAL (a helpless fall, landing_fall_special)
    if (--x->si[SI_GLIDE] <= 0) {
        x->si[SI_LANDING] = (s32)hp_hi(w, e, "landing_fall_special");
        x->jump_count = x->pk_hi_jumps;
        change(e, UST_FALL_SPECIAL);
        return;
    }
    // the landing (after 0x1acc128c5d frames) slides
    if (e->situation == SM_GROUND && (s32)x->status_frame > (s32)hp_hi(w, e, "0x1acc128c5d")) { change(e, UST_PK_HI_LANDING); return; }
    // the cancel (game_specialairhi's ENABLE_CANCEL at frame 60): the special or the shield -> a fall
    if (ult_sflag(x, 0x11) && (x->pad.trigger & 0xA)) { change(e, UST_PK_HI_FALL); return; }
    // the turn round (fn_44d60(false, false)): in GLIDING's first frames, pitched up past gliding_turn_angle
    if (x->pk_turn_frame > 0) x->pk_turn_frame--;
    glide_turn(w, e, x->pk_turn_frame > 0 && x->sf[SF_ANGLE] <= -hp_hi(w, e, "gliding_turn_angle"));
    glide_step(w, e);
    x->rot[0] = x->sf[SF_ANGLE];   // the model pitched with the glide (Posture.set_rot(ANGLE, ..), fn_25470)
    // a wall or a ceiling ends it (the game's DAMAGE_FLY_REFLECT_*: our fall)
    Vec2 p0 = { e->posture.pos.x, e->posture.pos.y + 6.0F }, p1 = { p0.x + x->sf[SF_X0] * lrf(e) * 3.0F, p0.y + x->sf[SF_Y0] * 3.0F };
    if (pk_blocked(w, p0, p1, -1)) {
        x->si[SI_LANDING] = (s32)hp_hi(w, e, "landing_fall_special");
        change(e, UST_FALL_SPECIAL);
        return;
    }
    e->posture.pos.x += x->sf[SF_X0] * lrf(e);
    e->posture.pos.y += x->sf[SF_Y0];
    e->kin.ch[KIN_SELF] = v3(x->sf[SF_X0] * lrf(e), x->sf[SF_Y0], 0.0F);
    if (x->motion_ended) ult_change_motion(w, e, H("special_air_hi"), 0.0F, 1.0F);
}

// HI_LANDING main 0x1c420: slides at max(|speed| x slide_landing_mul, slide_landing_speed), braking slide_landing_dec
static void hi_landing_enter(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 v = sm_absf(x->sf[SF_X0]) * hp_hi(w, e, "slide_landing_mul");
    if (v < hp_hi(w, e, "slide_landing_speed")) v = hp_hi(w, e, "slide_landing_speed");
    ult_change_kinetic(w, e, 6);   // GROUND_STOP
    ult_change_motion(w, e, H("special_air_hi_landing"), 0.0F, 1.0F);
    UltEnergy *st = &x->en[ULT_KE_STOP];
    ult_energy_enable(e, ULT_KE_STOP, true);
    st->speed[0] = v * lrf(e);
    st->brake[0] = hp_hi(w, e, "slide_landing_dec");
    st->accel[0] = 0.0F;
    x->jump_count = 0;
    x->pk_hi_used = 0;
}

static void hi_landing_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (e->situation == SM_AIR) { change(e, UST_FALL); return; }
    if (sm_absf(x->en[ULT_KE_STOP].speed[0]) <= hp_hi(w, e, "slide_landing_stop") + 1e-5F) change(e, UST_WAIT);
}

static void glide_end(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    (void)w;
    if (x->jump_count < x->pk_hi_jumps) x->jump_count = x->pk_hi_jumps;
}

// --- down special: TNT ---------------------------------------------------------------------------------------

// check_material_special_lw_generate_bomb (main 0xf113a0): dirt x cost_grade1 + wood x _grade2 + stone x _grade3 +
// iron x _grade4 >= cost_generade.
static bool tnt_affordable(World *w, const Entity *e)
{
    const UltExt *x = ult_cext(e);
    f32 pts = x->pk_material[PK_DIRT] * ult_vl(w, e, "param_special_lw", "cost_grade1") +
              x->pk_material[PK_WOOD] * ult_vl(w, e, "param_special_lw", "cost_grade2") +
              x->pk_material[PK_STONE] * ult_vl(w, e, "param_special_lw", "cost_grade3") +
              x->pk_material[PK_IRON] * ult_vl(w, e, "param_special_lw", "cost_grade4");
    return pts >= ult_vl(w, e, "param_special_lw", "cost_generade");
}

// BOMB's loop 0x41cb0 (fn_42cf0, fn_42f70, fn_433a0, the iron loop): the points paid from dirt, then wood, then stone,
// then iron (ours: whole materials, cheapest first).
static void tnt_pay(World *w, Entity *e)
{
    static const char *const kCost[4] = { "cost_grade1", "cost_grade2", "cost_grade3", "cost_grade4" };
    UltExt *x = ult_ext(e);
    s32 rem = (s32)ult_vl(w, e, "param_special_lw", "cost_generade");
    for (s32 k = PK_DIRT; k <= PK_IRON && rem > 0; k++) {
        s32 c = (s32)ult_vl(w, e, "param_special_lw", kCost[k]);
        if (c <= 0) continue;
        s32 n = (rem + c - 1) / c;
        if (n > x->pk_material[k]) n = x->pk_material[k];
        pk_sub_material(e, k, n);
        rem -= n * c;
    }
}

static bool tnt_out(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    return x->pk_tnt_piece >= 0 && pk_piece(w, x->pk_tnt_piece, x->pk_tnt_serial);
}

static void lw_bomb_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    // game_speciallw: GENERATE_BOMB at frame 18 -> the TNT (offset_x/y_ground, or _air: it falls)
    if ((ult_sflag(x, 0x0E) || x->status_frame >= 18) && !x->si[SI_MADE]) {
        x->si[SI_MADE] = 1;
        bool air = e->situation != SM_GROUND;
        f32 ox = ult_vl(w, e, "param_special_lw", air ? "offset_x_air" : "offset_x_ground");
        f32 oy = ult_vl(w, e, "param_special_lw", air ? "offset_y_air" : "offset_y_ground");
        Vec2 p = { e->posture.pos.x + ox * lrf(e), e->posture.pos.y + oy - (air ? 0.0F : ult_vl(w, e, "param_special_lw", "offset_y_ground")) };
        if (pk_tnt_spawn(w, e, p) >= 0) tnt_pay(w, e);
    }
    if (!x->motion_ended) return;
    if (e->situation != SM_GROUND) { change(e, UST_FALL); return; }
    // held, with redstone and the TNT on the floor: lay the redstone (LW_WAIT); else done
    if (held(e, 0x2) && x->pk_material[PK_REDSTONE] > 0 && tnt_out(w, e)) {
        redstone_start(w, e);
        change(e, UST_WAIT);
        return;
    }
    // a plain cast: a plate 2 ahead of him appears by itself as the status ends, no redstone paid (7 records after the TNT; sp_pickel_steve_tntone_nair 365; claim ult.pickel.plate-state)
    if (x->si[SI_MADE] == 1 && tnt_out(w, e)) pk_plate_spawn(w, e, e->posture.pos.x + 2.0F * lrf(e), e->posture.pos.y);
    change(e, UST_WAIT);
}

// fn_2eb60: the plate plate_offset_x ahead, linked to the TNT, for a redstone
static void place_plate(World *w, Entity *e)
{
    if (pk_plate_spawn(w, e, e->posture.pos.x + ult_vl(w, e, "param_special_lw", "plate_offset_x") * lrf(e), e->posture.pos.y))
        pk_sub_material(e, PK_REDSTONE, 1);
}

// LW_WAIT / LW_WALK (fn_39f60): the redstone laid while the special is held, the upper body's special_lw_loop over
// standing and walking (either way).
static void redstone_start(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    x->pk_ov = PK_OV_REDSTONE;
    x->pk_follow = 0;
    ult_partial_add(w, e, H("special_lw_loop"), 0.0F, 1.0F, false);
}

static void lw_plate_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    // game_speciallwend: GENERATE_PLATE -> the plate plate_offset_x ahead, linked to the TNT (fn_2eb60)
    if ((ult_sflag(x, 0x0F) || x->status_frame >= 18) && !x->si[SI_MADE]) {   // (frame 18; ours too without the script)
        x->si[SI_MADE] = 1;
        place_plate(w, e);
    }
    if (x->motion_ended) change(e, e->situation == SM_GROUND ? UST_WAIT : UST_FALL);
}

// --- down air: the anvil ----------------------------------------------------------------------------------------

static void dair_enter(World *w, Entity *e)
{
    // ATTACK_AIR_LW_START main 0x7aec0: the anvil when there's iron (check_material_attack_air_lw_generate), none out
    // and attack_air_lw_interval since the last; else attack_air_lw_fail
    UltExt *x = ult_ext(e);
    s32 need = (s32)ult_vl(w, e, "param_private", "0x188e0b0db2");
    bool can = x->pk_material[PK_IRON] >= (need > 0 ? need : 1) && x->pk_dair_forbid <= 0 && !pk_forge_of(w, e);
    ult_change_kinetic(w, e, 20);   // MOTION_FALL
    // (the status starts with the gravity speed cleared and no dive: the game's falls from 0 at the usual accel, 0, -0.07, -0.14 .. in sp_pickel_steve_air 926 .., Steve hangs in the air a moment
    // as the anvil is made; the stick down of the press does not fast fall; claim ult.pickel.dair-hang)
    // (Kinetic.clear_speed_attr(MAIN), both kinds: the motion, gravity, control and stop energies' speeds; game_attackairlw then
    // suspends the control energy to frame 20. A down air taken drifting stops dead: x held at -77.94 from the START record on
    // in the 2026-12-08 check of a run off the ledge, where ours drifted 8.5 on past the ledge; claim ult.pickel.dair-jump)
    static const s32 kMain[4] = { ULT_KE_MOTION, ULT_KE_GRAVITY, ULT_KE_CONTROL, ULT_KE_STOP };
    for (s32 i = 0; i < 4; i++) x->en[kMain[i]].speed[0] = x->en[kMain[i]].speed[1] = 0.0F;
    ult_sflag_set(x, ULT_SF_DIVE, false);
    x->attack_instance++;
    x->inflicted = 0;
    x->air_kind = 4;
    x->si[SI_FLAGS] = can ? PKF_FORGE : 0;
    if (can) x->pk_jump_backup = (u8)x->jump_count;   // (START main: IW_INT_JUMP_COUNT -> JUMP_COUNT_BACKUP with the anvil)
    ult_change_motion(w, e, H(can && ult_has_motion(w, e, "attack_air_lw") ? "attack_air_lw" : "attack_air_lw_fail"), 0.0F, 1.0F);
}

static void dair_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    Entity *forge = pk_forge_of(w, e);
    // riding the anvil (it places him: ult_pickel_obj.c): START's loop 0x80ef0 ends with the motion, into the LOOP status
    // on the ground (standing on the anvil) or Fall in the air
    if (forge) {
        if (x->motion_ended) change(e, e->situation == SM_GROUND ? UST_PK_ATTACK_AIR_LW_LOOP : UST_FALL);
        return;
    }
    // (the failed one, no anvil: the status goes on over a floor it reaches, with its gravity speed running, until its motion ends: Steve on the first anvil at 1038 of sp_pickel_steve_air keeps
    // 491 two records with ground true and ends in WAIT at 1040; claim ult.w52d.anvil-rise)
    bool fail = !(x->si[SI_FLAGS] & PKF_FORGE);
    if (e->situation == SM_GROUND && !fail) { change(e, UST_LANDING_ATTACK_AIR); return; }
    if (x->motion_ended) change(e, e->situation == SM_GROUND ? UST_WAIT : UST_FALL);
}

// ATTACK_AIR_LW_LOOP (main 0x7b5c0, loop 0x7fea0; exec 0x6c940 counts ATTACK_AIR_LW_COUNT): Steve stands on the falling
// anvil. Off the ground -> Fall; the anvil gone or unlinked -> Fall; the anvil on the ground -> LANDING_ATTACK_AIR. From
// attack_air_lw_enable_jump_frame (5) the jump button (or the flick) jumps off it; at attack_air_lw_attack_end_frame (30;
// attack_air_lw_attack_end_frame_outside_up, 400, with his hip + 3 above the blast zone's top, where no jump is taken) it
// goes on to ATTACK_AIR_LW_END. claim ult.pickel.dair-jump
static void dair_loop_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    Entity *forge = pk_forge_of(w, e);
    if (e->situation != SM_GROUND || !forge) { change(e, UST_FALL); return; }
    if (forge->situation == SM_GROUND) { change(e, UST_LANDING_ATTACK_AIR); return; }
    const Stage *st = world_stage(w);
    bool up = st && e->posture.pos.y + 3.0F * e->posture.scale > st->blast.top;   // (the hip's height: his position stands for it)
    s32 count = x->status_frame;
    s32 end = (s32)pp(w, e, up ? "attack_air_lw_attack_end_frame_outside_up" : "attack_air_lw_attack_end_frame");
    if (count >= (s32)pp(w, e, "attack_air_lw_enable_jump_frame") && !up && ult_ground_jump(w, e)) return;
    if (count >= end) change(e, UST_PK_ATTACK_AIR_LW_END);
}

// ATTACK_AIR_LW_END (main 0x7b780, loop 0x7f6a0): attack_air_lw_end on the anvil; the jump button jumps off it, from its
// cancel frame the ground / fall checks, at its end Wait or Fall. Its end unlinks the anvil, which falls on alone.
static void dair_end_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (ult_cancel_enabled(w, e) && e->situation != SM_GROUND) { change(e, UST_FALL); return; }
    if (x->motion_ended) { change(e, e->situation == SM_GROUND ? UST_WAIT : UST_FALL); return; }
    (void)ult_ground_jump(w, e);
}

// game_attackairlw's FORGE_GENERATE_ENABLE (frame 12; status flag 0x21000021): pay, forbid, drop the anvil under him.
static void dair_forge(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (!(x->si[SI_FLAGS] & PKF_FORGE) || (x->si[SI_FLAGS] & PKF_FORGE_DONE)) return;
    x->si[SI_FLAGS] |= PKF_FORGE_DONE;
    Entity *f = ult_article_generate(w, e, ULT_PICKEL_ARTICLE_FORGE);
    if (!f) return;
    s32 need = (s32)ult_vl(w, e, "param_private", "0x188e0b0db2");
    pk_sub_material(e, PK_IRON, need > 0 ? need : 1);
    x->pk_dair_forbid = (s16)ult_vl(w, e, "param_private", "attack_air_lw_interval");
    x->pk_forge = entity_handle(w, f);
}

// --- the overlay (the N1 / N3 / LW_WAIT / ATTACK statuses as the movement statuses' variants) ---------------------
// The game gives mining (N1_*), the continual blocks (N3_*), the redstone walk (LW_WAIT / LW_WALK / LW_WALK_BACK) and
// the sword / axe swings (ATTACK_WAIT .. ATTACK_LANDING_LIGHT: is_status_kind_attack 0x1E1..0x1EA) their own copies of
// the movement statuses, each with the swing as a partial motion over the upper body. Here the movement statuses
// carry it: UltExt.pk_ov says which, the partial (ult_partial_*) is the swing, and the swing's game script runs in place
// of the movement motion's (set_part_animcmd_fix). The hitboxes and the tool stay across the variants' changes
// (FS_KEEP_ATTACK | FS_KEEP_HIT when the previous status is one of them).

static bool ov_status(s32 s)
{
    return s == UST_WAIT || s == UST_WALK || s == UST_JUMP_SQUAT || s == UST_JUMP || s == UST_JUMP_AERIAL || s == UST_FALL ||
           s == UST_FALL_AERIAL || s == UST_LANDING || s == UST_LANDING_LIGHT || s == UST_SPECIAL_N;
}

// The variant ends (fn_60510 / fn_73ca0 / fn_4c360: remove_motion_partial, the tool out of the hand): the movement
// status goes on plain; a walk backwards stops.
static void ov_end(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    bool lw = x->pk_ov == PK_OV_REDSTONE && (x->status == UST_WAIT || x->status == UST_WALK);
    x->pk_ov = PK_OV_NONE;
    x->pk_follow = lw ? PK_FOLLOW_LW_END : 0;
    x->pk_air_count = 0;
    x->pk_build_count = 0;
    x->pk_dig_len = 0;
    x->pk_held = -1;
    x->pk_lock = 0;
    // (the game's attack statuses end the swing with the status: the neutral air's landing, ATTACK_LANDING_LIGHT, with its motion, where the sim's overlay ends with the swing's clip a few ticks
    // before; the hold counts from that end: sp_pickel_steve_air 391 + 60, claim ult.pickel.arm-hold)
    int hold = ULT_PARTIAL_HOLD;
    if (x->status == UST_LANDING_LIGHT || x->status == UST_LANDING) {
        const UltMotionDef *lm = ult_motion_def(w, e, x->motion);
        if (lm && x->rate > 0.0F && lm->end > x->frame) {
            f32 left = (lm->end - x->frame) / x->rate;
            int k = (int)left;
            hold = (f32)k < left ? k + 1 + ULT_PARTIAL_HOLD - 1 : k + ULT_PARTIAL_HOLD - 1;
        }
    }
    ult_partial_hold(w, e, hold);
    // the redstone walk's status ends into a fresh Wait whose PREV_STATUS_KIND is LW_WAIT (sp_pickel_down 461: anim_frame 0, prev_state 532)
    if (lw || (x->status == UST_WALK && x->pk_back)) ult_request_status(e, UST_WAIT);
}

// ult_game.c's status change: the Wait after the redstone walk remembers the LW_WAIT it came from.
s32 ult_pickel_prev_fix(Entity *e, s32 old)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return old;
    UltExt *x = ult_ext(e);
    if (x->pk_follow != PK_FOLLOW_LW_END) return old;
    x->pk_follow = 0;
    return old == UST_WAIT || old == UST_WALK ? (s32)UST_PK_LW_WAIT : old;
}

// The partial's motion-list cancel frame (FighterMotionModuleImpl::get_cancel_frame; fn_3c460): the swing may be left,
// or repeated, from there.
static bool swing_cancel(World *w, const Entity *e)
{
    const UltExt *x = ult_cext(e);
    const UltMotionDef *m = ult_motion_def(w, e, x->part_motion);
    return m && m->cancel_frame > 0 && x->part_frame >= (f32)m->cancel_frame;
}

// The dig's swing is over: the partial at its last frame, or reaching it in this tick's motion update. The game repeats the 18-frame special_n1 every
// 18 records (the debris and its sound at 340, 358, 376, sp_pickel_steve_craft_mined): its status code sees the end in the record the frame reaches it,
// where ours runs before the update and saw it a record late (19; claim ult.pickel.mine-swing-18). Frame 18 itself is not shown, as in the game.
static bool swing_over(World *w, const Entity *e)
{
    const UltExt *x = ult_cext(e);
    if (x->part_motion < 0 || x->part_ended) return true;
    const UltMotionDef *m = ult_motion_def(w, e, x->part_motion);
    return m && !(m->flags & 0x2) && m->end > 0.0F && !x->part_changed && x->part_frame + x->part_rate >= m->end;
}

// The swing's follow-through (fn_24750, the special let go): the partial's rest over follow_through_frame frames.
static void follow_through(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->pk_follow) return;
    x->pk_follow = 1;
    const UltMotionDef *m = ult_motion_def(w, e, x->part_motion);
    f32 n = sn(w, e, "follow_through_frame");
    // The game sets the rate before the tick's motion update, so the tick it is called in is the first of the n: the rate is fitted from the frame before this tick's step, and that step
    // is taken again with it (sp_pickel_mine: the special let go at 342 / 410 ends the status at 352 / 420, 10 ticks; claim ult.pickel.follow-through)
    if (m && x->part_rate == 1.0F && x->part_frame >= 1.0F && m->end - (x->part_frame - 1.0F) >= 0.0F && n > 0.0F) {
        f32 from = x->part_frame - 1.0F;
        x->part_rate = (m->end - from) / n + 0.001F;
        x->part_frame = from + x->part_rate;
        if (x->part_frame >= m->end) x->part_frame = m->end, x->part_ended = 1;
    }
}

// The ATTACK variants (fn_82860, fn_82140, fn_84480): the swing ends -> plain; past its cancel frame with the attack
// button held it swings again from 0 (set_frame_partial_sync_anim_cmd_revised); before the cancel frame, or held, only
// the variants' own walk, walk back and jump are taken (pk_lock); the up air's ends on landing.
static void attack_tick(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->part_motion < 0 || x->part_ended) { ov_end(w, e); return; }
    if (x->pk_atk == PK_ATK_AIR_HI && e->situation == SM_GROUND) { ov_end(w, e); return; }
    bool cancel = swing_cancel(w, e), held = (x->pad.button & 0x1) != 0;
    if (cancel && held) {
        ult_partial_restart(w, e, 0.0F);
        ult_hit_clear_attacks(e);
        x->attack_instance++;
        x->inflicted = 0;
        x->pk_attack_dur = 0.0F;
        cancel = false;
    }
    x->pk_lock = (u8)(!cancel || held);
}

// The status exec's start for Steve: the overlay's work this frame (the swing, the special's count, a dig, a block,
// the redstone).
void ult_pickel_tick(World *w, Entity *e)
{
    if (!ult_pickel_is(w, e)) return;
    UltExt *x = ult_ext(e);
    if (x->pk_ov == PK_OV_NONE) return;
    if (!ov_status(x->status)) { ov_end(w, e); return; }
    bool b = held(e, 0x2);
    bool ground = e->situation == SM_GROUND;
    if (x->pk_ov == PK_OV_ATTACK) { attack_tick(w, e); return; }
    if (x->pk_ov == PK_OV_REDSTONE) {
        if (x->status != UST_WAIT && x->status != UST_WALK) { ov_end(w, e); return; }
        if (!x->pk_follow) {
            if (b) return;   // laying the redstone
            // let go (fn_3a800): the upper body's special_lw_end_upper places the plate while he stands or walks on
            x->pk_follow = 1;
            ult_partial_add(w, e, H("special_lw_end_upper"), 0.0F, 1.0F, false);
            return;
        }
        // (game_speciallwend's GENERATE_PLATE frame 18; the sim's partial starts a tick after the status's and sees the release a tick late: 16 on its count is the status's frame 18)
        if (x->pk_follow == 1 && x->part_frame >= 16.0F) {
            x->pk_follow = 2;
            place_plate(w, e);
        }
        // the status ends 19 ticks after the special is let go, two before the upper motion's end (sp_pickel_down 442 -> 461, 560 -> 579; claim ult.pickel.lw-end-frame)
        if (x->pk_follow == 2 && x->part_frame >= 17.0F) x->part_ended = 1;
        if (x->part_motion < 0 || x->part_ended) ov_end(w, e);
        return;
    }
    if (x->pk_ov == PK_OV_MINE) {
        if (!b) {   // let go: the swing follows through, then the plain status
            x->pk_dig_count = 0;
            follow_through(w, e);
            if (x->part_motion < 0 || x->part_ended) ov_end(w, e);
            return;
        }
        if (swing_over(w, e)) ult_partial_restart(w, e, 0.0F), mine_fx_swing(w, e);   // the swing again
        x->pk_held = (s8)x->pk_dig_tool;
        if (ground) {
            x->pk_air_count = 0;
            dig_tick(w, e);
            return;
        }
        // fn_250d0 / fn_69600: the special held in the air past count_to_generate_pickelobject -> N3_FALL
        if (++x->pk_air_count > (s16)sn(w, e, "count_to_generate_pickelobject")) {
            x->pk_air_count = 0;
            ult_partial_remove(w, e);
            x->pk_ov = PK_OV_BUILD;
            ult_change_status(w, e, UST_SPECIAL_N);
        }
        return;
    }
    // PK_OV_BUILD: CONTINUAL_SPECIAL_N3 every continuous_generate_frame frames held (fn_2dff0, fn_4d710)
    if (!b) { ov_end(w, e); return; }
    if (x->status == UST_SPECIAL_N) return;   // (its own block at the script's frame)
    if (x->part_motion >= 0 && x->part_ended) ult_partial_remove(w, e);
    if (++x->pk_build_count >= (s16)sn(w, e, "continuous_generate_frame")) {
        x->pk_build_count = 0;
        // fn_4f270: each block the upper body's special_n3 swing again (its failure's when none is made)
        bool made = make_block(w, e) >= 0;
        ult_partial_add(w, e, H(made ? "special_n3" : "special_n3_failure"), 0.0F, 1.0F, false);
    }
    // the air speed's cap while building (fn_55120: x continuous_generate_x_mul)
    if (!ground) {
        f32 cap = ult_fp(w, e, "air_speed_x_stable") * sn(w, e, "continuous_generate_x_mul");
        UltEnergy *c = &x->en[ULT_KE_CONTROL];
        if (c->stable[0] > cap) c->stable[0] = cap;
    }
}

// The swings (ATTACK pre 0x89470): the jab, the forward tilt and the neutral air swing the sword (attack_s3_s), the up
// tilt the axe (attack_hi3), the up air (attack_air_hi_upper), each as the upper body's partial over the movement status
// he's in: standing (ATTACK_WAIT), walking on (ATTACK_WALK; a forward tilt turned round walks the new way), in the air
// (ATTACK_JUMP / _JUMP_AERIAL / _FALL / _FALL_AERIAL as they were). The other attacks are the common statuses.
bool ult_pickel_attack_start(World *w, Entity *e, bool air)
{
    if (!ult_pickel_is(w, e)) return false;
    UltExt *x = ult_ext(e);
    u32 c = x->pad.cmd;
    f32 sx = x->pad.stick[0] * lrf(e), sy = x->pad.stick[1];
    u8 kind;
    s32 target = x->status;
    if (!air) {
        if (c & (ULT_CMD_ATTACK_S4 | ULT_CMD_ATTACK_HI4 | ULT_CMD_ATTACK_LW4 | ULT_CMD_ATTACK_LW3)) return false;
        if (!(c & (ULT_CMD_ATTACK_N | ULT_CMD_ATTACK_S3 | ULT_CMD_ATTACK_HI3))) return false;
        kind = (c & ULT_CMD_ATTACK_HI3) ? PK_ATK_HI3 : PK_ATK_S3;
        // a forward tilt against the facing (get_attack_s3_turn): turned round, it walks the new way; an up tilt held
        // back (attack_hi3_fb_kind B): turned round
        bool turned = kind == PK_ATK_S3 && (c & ULT_CMD_ATTACK_S3) && sx < 0.0F;
        if (kind == PK_ATK_HI3 && sx < 0.0F && sm_absf(sx) >= ult_cp(w, e, "walk_stick_x")) turned = true;
        if (turned) e->posture.facing = -e->posture.facing;
        // (a forward tilt pressed with the stick already past walk_stick_x starts as ATTACK_WALK, the walk it would have begun; claim ult.pickel.ftilt-walk-start)
        bool leaning = kind == PK_ATK_S3 && (c & ULT_CMD_ATTACK_S3) && sx >= ult_cp(w, e, "walk_stick_x");
        target = (turned && kind == PK_ATK_S3) || leaning || x->status == UST_WALK ? UST_WALK : UST_WAIT;
    } else {
        if (!(c & ULT_CMD_ATTACK_AIR)) return false;
        // Control::attack_air_kind: the stick's larger axis past attack_air_neutral_x / _y
        f32 nx = ult_cp(w, e, "attack_air_neutral_x"), ny = ult_cp(w, e, "attack_air_neutral_y");
        bool vert = sm_absf(sy) > sm_absf(sx);
        bool hi = vert && sy >= ny;
        bool other = vert ? sy <= -ny : (sx >= nx || sx <= -nx);
        if (other) return false;   // forward, back and down airs: their own statuses
        kind = hi ? PK_ATK_AIR_HI : PK_ATK_S3;
        if (target != UST_JUMP && target != UST_JUMP_AERIAL && target != UST_FALL && target != UST_FALL_AERIAL) target = UST_FALL;
    }
    ult_pad_clear_commands(e);
    if (x->pk_ov != PK_OV_NONE && x->pk_ov != PK_OV_ATTACK) ov_end(w, e);
    ult_hit_clear_attacks(e);
    x->attack_instance++;
    x->inflicted = 0;
    x->pk_attack_dur = 0.0F;
    x->pk_atk = kind;
    x->pk_ov = PK_OV_ATTACK;
    x->pk_back = 0;
    // (the game adds the swing in the status's pre, ahead of the motion update: the jab's hitboxes come a tick before the engine's, sp_pickel_steve_tilts 394 against 395: it starts at frame 1)
    ov_swing(w, e, kind == PK_ATK_HI3 ? "attack_hi3" : kind == PK_ATK_AIR_HI ? "attack_air_hi_upper" : "attack_s3_s", 1.0F);
    x->pk_lock = 1;
    if (target != x->status) ult_request_status(e, target);
    return true;
}

// The status the up air's swing lands in (ATTACK_FALL's loop, fn_84...: ATTACK_AIR_HI with the swing's ENABLE_LANDING flag (INSTANCE_WORK_ID_FLAG 0xE3: on from its frame 2, off at 16)
// is LANDING_ATTACK_AIR with the up air's lag, else LANDING; sp_pickel_steve_air 797: rate 19 / 10 and the motion 29 frames); the neutral air's stays the movement's landing
s32 ult_pickel_landing(World *w, Entity *e, s32 dflt)
{
    if (!ult_pickel_is(w, e)) return dflt;
    UltExt *x = ult_ext(e);
    if (x->pk_ov != PK_OV_ATTACK || x->pk_atk != PK_ATK_AIR_HI) return dflt;
    if (!ult_iflag(x, 0xE3)) return UST_LANDING;
    x->air_kind = 3;
    return UST_LANDING_ATTACK_AIR;
}

// SPECIAL_HI_GLIDING sets GroundModule::set_rhombus_modify(1) and its end resets it; the crash into the floor (DAMAGE_FLY_REFLECT_D, 78, entered from the glide) still has it in its first
// tick (the game's record of the crash shows the box, sp_pickel_steve_elytra 448)
bool ult_pickel_glide_shape(World *w, const Entity *e)
{
    const UltExt *x = ult_cext(e);
    return ult_pickel_is(w, e) && (x->status == UST_PK_HI_GLIDING || (x->status == UST_DAMAGE_FLY_REFLECT_D && x->prev_status == UST_PK_HI_GLIDING));
}

// Mining and the redstone limit the movement statuses to walking (either way), jumping and falling (the N1 / LW loops);
// a swing does until its cancel frame, and while the attack button holds it.
bool ult_pickel_restrict(const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return false;
    const UltExt *x = ult_cext(e);
    return x->pk_ov == PK_OV_MINE || x->pk_ov == PK_OV_REDSTONE || (x->pk_ov == PK_OV_ATTACK && x->pk_lock);
}

s32 ult_pickel_overlay(const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return 0;
    const UltExt *x = ult_cext(e);
    return x->pk_ov == PK_OV_NONE ? 0 : x->pk_ov == PK_OV_ATTACK ? 1 : 2;
}

// The redstone walk is the movement statuses plus the overlay here; the game's is its own status family (SPECIAL_LW_WAIT / WALK / WALK_BACK 0x214 .. 0x216,
// kinetic type 6, PREV_STATUS_KIND the SPECIAL_LW before it, sp_pickel_down 442 .. 460): the trace says so (divergence ult.pickel.lw-wait-overlay).
bool ult_pickel_trace_lw(const Entity *e, s32 *state, s32 *prev, s32 *kinetic, u32 *energies)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return false;
    const UltExt *x = ult_cext(e);
    if (x->pk_ov == PK_OV_ATTACK || x->pk_ov == PK_OV_MINE) {
        // the swings (ATTACK_WAIT 0x1E1 ..) and mining (SPECIAL_N1_WAIT 0x1EE ..): each family is the ten movement statuses in this order (lua_const FIGHTER_PICKEL_STATUS_KIND_*);
        // the trace names the game's id of the one the overlay rides (PB-W-U-DESYNC4: fx sweep pickel jab / ftilt / nair). The fields they carry stay ours (divergence ult.pickel.overlay-ids)
        static const s32 kMove[10] = { UST_WAIT, UST_WALK, -1, UST_JUMP_SQUAT, UST_JUMP, UST_JUMP_AERIAL, UST_FALL, UST_FALL_AERIAL, UST_LANDING, UST_LANDING_LIGHT };
        for (s32 i = 0; i < 10; i++) {
            if (kMove[i] != x->status) continue;
            *state = (x->pk_ov == PK_OV_ATTACK ? 0x1E1 : 0x1EE) + (i == 1 && x->pk_back ? 2 : i);
            return true;
        }
        return false;
    }
    if (x->pk_ov != PK_OV_REDSTONE || (x->status != UST_WAIT && x->status != UST_WALK)) return false;
    *state = x->status == UST_WAIT ? UST_PK_LW_WAIT : x->pk_back ? UST_PK_LW_WALK + 1 : UST_PK_LW_WALK;
    *prev = UST_SPECIAL_LW;
    *kinetic = 6;
    *energies = 760;   // (kinetic type 6's mask)
    return true;
}

bool ult_pickel_walk_back(const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE && ult_cext(e)->pk_back && ult_cext(e)->pk_ov != PK_OV_NONE;
}

void ult_pickel_walk_dir(Entity *e, bool back)
{
    if (e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE) ult_ext(e)->pk_back = back ? 1 : 0;
}

// The variants keep their hitboxes and their attack's contacts from one to the next (their pre's FS_KEEP_ATTACK).
bool ult_pickel_keeps_attack(const Entity *e, s32 from, s32 to)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return false;
    return ult_cext(e)->pk_ov == PK_OV_ATTACK && ov_status(from) && ov_status(to) && to != UST_SPECIAL_N && from != UST_SPECIAL_N;
}

// The variants' walk speeds (calc_param 0x6fcf0 N1 walk_speed_mul, 0x706f0 LW fuze_x_mul; ATTACK_WALK the plain walk;
// building, the N3 walk's get_special_n3_walk_speed_max x continuous_generate_x_mul: ours walk_speed_max x it).
f32 ult_pickel_walk_mul(World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return 1.0F;
    u8 ov = ult_cext(e)->pk_ov;
    if (ov == PK_OV_MINE) return sn(w, e, "walk_speed_mul");
    if (ov == PK_OV_REDSTONE) return ult_vl(w, e, "param_special_lw", "fuze_x_mul");
    if (ov == PK_OV_BUILD) return sn(w, e, "continuous_generate_x_mul");
    return 1.0F;
}

// --- the grab: the fishing rod (CATCH_PULL 0x76230 / 0x87eb0) ------------------------------------------------------
// The catch boxes are the game script's (game_catch: the line's end on the throw joint, far out in the cast); the held
// fighter is reeled in: the line from the throw joint to where it was caught shortens by param_private catch_pull_speed
// a frame (STATUS_CATCH_PULL_WORK_FLOAT_LINE_LENGTH), CATCH_PULL lasting until it is within catch_pull_end_length; the
// held fighter's capture link follows the line's end (claim ult.pickel.catch-pull). The rod and its float are the
// fishingrod article's (drawn from the fighter's state, not simulated: divergence ult.pickel.fishingrod).
void ult_pickel_catch_line(World *w, Entity *e)
{
    if (!ult_pickel_is(w, e)) return;
    UltExt *x = ult_ext(e);
    if (x->status != UST_CATCH_PULL || x->catch_target < 0 || x->catch_target >= w->nentities) return;
    if (x->pk_line < 0.0F) {
        Vec3 r;
        Entity *v = &w->entities[x->catch_target];
        // (another game's fighter on the line, a mixed match or Half n Half: its own position, in Ultimate's units; its skeleton isn't
        // Ultimate's, and reading it as one ran past the joints, FUZZ-HNH)
        if (v->game != SM_GAME_ULTIMATE || !ult_joint_world(w, v, H("rot"), &r)) {
            const f32 k = v->game == SM_GAME_ULTIMATE ? 1.0F : xg_unit_ratio(w, v, e);
            r = (Vec3){ v->posture.pos.x * k, v->posture.pos.y * k, v->posture.pos.z * k };
        }
        f32 dx = r.x - x->throw_joint.x, dy = r.y - x->throw_joint.y, d = sm_sqrtf(dx * dx + dy * dy);
        x->pk_line = d;
        x->pk_line_dir[0] = d > 0.0F ? dx / d : 0.0F;
        x->pk_line_dir[1] = d > 0.0F ? dy / d : 0.0F;
    } else {
        x->pk_line -= pp(w, e, "catch_pull_speed");
        if (x->pk_line < 0.0F) x->pk_line = 0.0F;
    }
    x->throw_joint.x += x->pk_line_dir[0] * x->pk_line;
    x->throw_joint.y += x->pk_line_dir[1] * x->pk_line;
}

bool ult_pickel_reeling(World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return false;
    const UltExt *x = ult_cext(e);
    return x->status == UST_CATCH_PULL && x->catch_target >= 0 && x->pk_line_dir[0] * x->pk_line_dir[0] + x->pk_line_dir[1] * x->pk_line_dir[1] > 0.0F &&
           x->pk_line > pp(w, e, "catch_pull_end_length");
}

// Steve's GUARD / GUARD_ON loops (0x89050, 0x89260): the special pressed with TABLE_RECREATE_FRAME 0 ->
// RECREATE_TABLE (the shield's own checks first: check_guard_attack_special_hi, then this).
bool ult_pickel_guard(World *w, Entity *e)
{
    if (!ult_pickel_is(w, e)) return false;
    UltExt *x = ult_ext(e);
    if (x->pk_recreate != 0 || !(x->pad.trigger & 0x2)) return false;
    change(e, UST_PK_RECREATE_TABLE);
    return true;
}

// --- ACMD: the tools, the status flags past bit 31, the conditions ------------------------------------------------

static u32 a_tag(const u32 *args, u32 nargs, u32 k) { u32 i = 3 + 2 * k; return i < nargs ? args[i] >> 24 : ULT_ARG_NONE; }
static u32 a_val(const u32 *args, u32 nargs, u32 k) { u32 i = 3 + 2 * k; return i + 1 < nargs ? args[i + 1] : 0; }
static u32 crc(const char *s) { return ult_crc32(s, strlen(s)); }

// Steve's game-script ops (ult_game.c script_flow, before its own): true when taken, *next the op to go on at.
bool ult_pickel_script(World *w, Entity *e, u32 op, const u32 *args, u32 nargs, u32 *next)
{
    if (!ult_pickel_is(w, e) || nargs < 3) return false;
    UltExt *x = ult_ext(e);
    u32 name = args[0];
    u32 k0 = a_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
    u32 npairs = (nargs - 3) / 2;
    // MotionModule::set_rate_partial(self, MOTION_PART_SET_KIND_UPPER_BODY, rate): the swing's rate (the gold tools'
    // faster swings, game_attacks3 / attackhi3)
    if (op == ULT_SOP_MOTION && name == crc("MotionModule::set_rate_partial") && npairs >= k0 + 2) {
        if (x->part_motion >= 0) x->part_rate = ult_arg_num(args, nargs, k0 + 1);
        *next = SM_SOP_NEXT;
        return true;
    }
    if (op == ULT_SOP_VARIABLE && name == crc("WorkModule::set_int") && npairs >= k0 + 2) {
        u32 v = a_val(args, nargs, k0), id = a_val(args, nargs, k0 + 1);
        if (id == 0x100000D2u) {   // INT_REQUEST_HAVE_CRAFT_WEAPON_KIND: that tool in hand (set_have_craft_weapon)
            s32 k = (s32)v;
            x->pk_held = (s8)(k >= 0 && k < PK_NTOOL && x->pk_tool_dur[k] > 0.0F ? k : -1);
            *next = SM_SOP_NEXT;
            return true;
        }
        return false;
    }
    if (op == ULT_SOP_VARIABLE && name == crc("WorkModule::set_float") && npairs >= k0 + 2) {
        if (a_val(args, nargs, k0 + 1) == 0x50u) {   // FLOAT_ATTACK_DURABILITY
            x->pk_attack_dur = ult_arg_num(args, nargs, k0);
            *next = SM_SOP_NEXT;
            return true;
        }
        if (a_val(args, nargs, k0 + 1) == 0x100000Au) {   // STATUS_ATTACK_FLOAT_ATTACK_LW4_MELT_LR: the next lava's side
            x->pk_melt_lr = ult_arg_num(args, nargs, k0);
            *next = SM_SOP_NEXT;
            return true;
        }
        return false;
    }
    if (op == ULT_SOP_VARIABLE && name == crc("WorkModule::on_flag") && npairs >= k0 + 1) {
        u32 id = a_val(args, nargs, k0);
        if (id == 0x200000E5u) { x->pk_held = -1; *next = SM_SOP_NEXT; return true; }   // REQUEST_REMOVE_HAVE_CRAFT_WEAPON
        if (id == 0x2100000Fu && x->status == UST_THROW) {   // STATUS_THROW_FLAG_FORGE_GENERATE_ENABLE: the down throw's anvil
            pk_throw_forge(w, e);
            *next = SM_SOP_NEXT;
            return true;
        }
        if (id == 0x21000021u) {   // STATUS_ATTACK_FLAG_FORGE_GENERATE_ENABLE: the down air's anvil
            if (x->status == UST_PK_ATTACK_AIR_LW_START) dair_forge(w, e);
            *next = SM_SOP_NEXT;
            return true;
        }
        return false;
    }
    if (op == ULT_SOP_IF && (name == crc("WorkModule::get_int64") || name == crc("WorkModule::get_int")) && npairs >= k0 + 1) {
        u32 id = a_val(args, nargs, k0);
        s32 v;
        if (!ult_pickel_script_int(e, id, &v)) return false;
        u32 flags = args[2];
        u32 cmp = (flags >> 8) & 0xFF;
        bool t;
        if (cmp == ULT_CMP_NONE) {
            t = v != 0;
        } else {
            s32 rhs = npairs > k0 + 1 ? (s32)a_val(args, nargs, npairs - 1) : 0;
            t = cmp == ULT_CMP_EQ ? v == rhs : cmp == ULT_CMP_NE ? v != rhs : cmp == ULT_CMP_LT ? v < rhs : cmp == ULT_CMP_LE ? v <= rhs
                : cmp == ULT_CMP_GT ? v > rhs : v >= rhs;
        }
        if (flags & 1) t = !t;
        u32 target = args[1];
        *next = t ? SM_SOP_NEXT : (target != ULT_NO_TARGET ? target : SM_SOP_NEXT);
        return true;
    }
    return false;
}

// --- dispatch ----------------------------------------------------------------------------------------------

bool ult_pickel_has(World *w, Entity *e, s32 status)
{
    if (!ult_pickel_is(w, e)) return false;
    if (ult_lua_owns(w, e, status)) return false;   // the interpreter runs this status (ULT_LUA_SPECIALS)
    if (status == UST_SPECIAL_HI) return !ult_cext(e)->pk_hi_used || e->situation == SM_GROUND;
    return status == UST_SPECIAL_N || status == UST_SPECIAL_S || status == UST_SPECIAL_LW || pk_status(status);
}


// ref: lua2cpp_common sub_set_special_start_common_kinetic_setting (the common start of an air special; Steve's SPECIAL_LW_BOMB main calls it with param_special_lw, whose air entries are
// start_speed_x_mul 0.5, brake_x 0.01, control accel / max x mul 0.5, speed_y mul 0.01 + add 1, accel_y mul 0.75): KT_AIR_STOP, the sideways speed halved onto the control energy (stable and
// limit at half the air speed, half the accelerations), the gravity energy restarted at 1 + 0.01 x the speed it had, accelerating by 0.75 x air_accel_y (a small hop: sp_pickel_steve_block 506,
// 0.986 up, -0.0525 a record)
static void air_special_start(World *w, Entity *e, const char *prm)
{
    UltExt *x = ult_ext(e);
    f32 s[2];
    ult_sum_speed(e, s);
    f32 xm = ult_vl(w, e, prm, "start_speed_x_mul_air"), brake = ult_vl(w, e, prm, "start_brake_x_air"), cam = ult_vl(w, e, prm, "start_control_accel_x_mul_air"),
        cmx = ult_vl(w, e, prm, "start_control_max_speed_x_mul_air"), sya = ult_vl(w, e, prm, "start_speed_y_air"), sym = ult_vl(w, e, prm, "start_speed_y_mul_air"),
        syd = ult_vl(w, e, prm, "start_speed_y_add_air"), aym = ult_vl(w, e, prm, "start_accel_y_mul_air"), mym = ult_vl(w, e, prm, "start_max_speed_y_mul_air");
    s32 sty = (s32)ult_vl(w, e, prm, "start_stop_y_frame_air");
    f32 sx = xm != 0.0F ? s[0] * xm : s[0];
    ult_change_kinetic(w, e, 11);
    if (cam != 0.0F || cmx != 0.0F) {
        ult_energy_enable(e, ULT_KE_STOP, false);
        f32 st = ult_fp(w, e, "air_speed_x_stable"), mu = ult_fp(w, e, "air_accel_x_mul"), ad = ult_fp(w, e, "air_accel_x_add");
        if (cmx != 0.0F) st *= cmx;
        if (cam != 0.0F) mu *= cam, ad *= cam;
        ult_energy_reset(w, e, ULT_KE_CONTROL, 0, sx, 0.0F);
        UltEnergy *c = &x->en[ULT_KE_CONTROL];
        c->speed[0] = sx;
        if (brake != 0.0F) c->brake[0] = brake;
        c->stable[0] = c->limit[0] = st;
        c->mul_x = mu, c->add_x = ad;
        ult_energy_enable(e, ULT_KE_CONTROL, true);
    } else {
        x->en[ULT_KE_STOP].speed[0] = sx;
        if (brake != 0.0F) x->en[ULT_KE_STOP].brake[0] = brake;
    }
    ult_energy_reset(w, e, ULT_KE_GRAVITY, 0, 0.0F, 0.0F);
    UltEnergy *g = &x->en[ULT_KE_GRAVITY];
    if (sty != 0) {
        g->accel[1] = 0.0F;
    } else {
        g->speed[1] = sya != 0.0F ? sya : (sym != 0.0F ? s[1] * sym : s[1]) + syd;
        g->accel[1] = aym != 0.0F ? -aym * ult_fp(w, e, "air_accel_y") : -ult_fp(w, e, "air_accel_y");
        f32 lim = ult_fp(w, e, "air_speed_y_stable");
        if (mym != 0.0F) lim *= mym;
        g->limit[1] = g->stable[1] = lim;
    }
    ult_energy_enable(e, ULT_KE_GRAVITY, true);
}

bool ult_pickel_enter(World *w, Entity *e, s32 status)
{
    if (status == UST_CATCHED_PICKEL_TROLLEY) { pk_catched_enter(w, e); return true; }   // (any fighter: a cart's catch)
    if (!ult_pickel_has(w, e, status)) return false;
    UltExt *x = ult_ext(e);
    bool ground = e->situation == SM_GROUND;
    switch (status) {
    case UST_SPECIAL_N: {
        if (!ground) { block_enter(w, e); return true; }
        // pre 0x91660: the table re-made (guard held); crafting near it; else mining
        // (SPECIAL_N's pre interrupts into these: PREV_STATUS_KIND stays the status before SPECIAL_N, sp_pickel_mine 481)
        s32 pp = x->prev_status;
        if (x->pk_recreate == 0 && held(e, 0x8)) { ult_change_status(w, e, UST_PK_RECREATE_TABLE); x->prev_status = pp; return true; }
        s32 fr;
        if (x->pk_disable_craft <= 0 && pk_table_near(w, e) && x->prev_status != UST_PK_N2_SUCCESS && craft_plan(w, e, &fr)) {
            ult_change_status(w, e, UST_PK_N2);
            x->prev_status = pp;
            return true;
        }
        // mining: N1_WAIT standing, N1_WALK out of a walk (the walk goes on, either way)
        mine_start(w, e, x->prev_status == UST_WALK ? UST_WALK : UST_WAIT);
        return true;
    }
    case UST_PK_N2:
        ult_change_kinetic(w, e, 6);
        ult_change_motion(w, e, H("special_n2_start"), 0.0F, 1.0F);
        x->pk_held = -1;
        return true;
    case UST_PK_N2_CRAFT: {
        s32 fr = 0;
        if (!craft_plan(w, e, &fr)) { ult_change_status(w, e, UST_PK_N2_FAILURE); return true; }
        ult_change_kinetic(w, e, 6);
        ult_change_motion(w, e, H("special_n2"), 0.0F, 1.0F);
        x->si[SI_FRAMES] = fr;
        craft_fx(w, e, true);
        craft_gauge_max_rate(w, e, 0.0F);
        return true;
    }
    case UST_PK_N2_SUCCESS:
        craft_gauge_max_rate(w, e, 1.0F);
        craft_apply(w, e);
        x->pk_disable_craft = (s16)sn(w, e, "disable_craft_frame");
        ult_change_kinetic(w, e, 6);
        ult_change_motion(w, e, H("special_n2_end"), 0.0F, 1.0F);
        return true;
    case UST_PK_N2_FAILURE:
        ult_change_kinetic(w, e, 6);
        ult_change_motion(w, e, H("special_n2_failure"), 0.0F, 1.0F);
        return true;
    case UST_PK_RECREATE_TABLE:
        ult_change_kinetic(w, e, 6);
        ult_change_motion(w, e, H("special_n2_start"), 0.0F, 1.0F);
        // RECREATE_TABLE main 0x7bed0: create_table(materials, no retry), then TABLE_RECREATE_FRAME = 0x1f3feb8acd (18) either way
        (void)make_table(w, e);
        x->pk_recreate = (s16)ult_vl(w, e, "param_private", "0x1f3feb8acd");
        return true;
    case UST_SPECIAL_S: s_enter(w, e); return true;
    case UST_PK_S_FAILED:
        ult_change_kinetic(w, e, ground ? 6 : 0);
        ult_change_motion(w, e, H(ground ? "special_s_failed" : "special_air_s_failed"), 0.0F, 1.0F);
        return true;
    case UST_PK_S_RIDE: s_ride_enter(w, e); return true;
    case UST_PK_S_DRIVE: s_drive_enter(w, e); return true;
    case UST_PK_S_JUMP: s_jump_enter(w, e); return true;
    case UST_SPECIAL_HI:
        // SPECIAL_HI main 0x7bc20: from the ground a jump first (HI_JUMP: KINETIC_TYPE_JUMP until it stops rising)
        if (ground) {
            ult_set_situation(w, e, SM_AIR);
            hi_jump_kinetic(w, e);
            ult_change_motion(w, e, H("special_hi_start"), 0.0F, 1.0F);
            x->status = UST_PK_HI_JUMP;   // (the status itself: HI_JUMP)
            e->sm.id = x->status;
        } else {
            ult_change_status(w, e, UST_PK_HI_WAIT);
        }
        return true;
    case UST_PK_HI_JUMP:
        ult_set_situation(w, e, SM_AIR);
        hi_jump_kinetic(w, e);
        ult_change_motion(w, e, H("special_hi_start"), 0.0F, 1.0F);
        return true;
    case UST_PK_HI_WAIT: hi_wait_enter(w, e, x->prev_status == UST_PK_HI_JUMP); return true;
    case UST_PK_HI_GLIDING: hi_gliding_enter(w, e); return true;
    case UST_PK_HI_LANDING: hi_landing_enter(w, e); return true;
    case UST_PK_HI_FALL:   // SPECIAL_HI_FALL main 0x1cf20: a fall, no up special until a landing
        ult_change_kinetic(w, e, 0);
        ult_change_motion(w, e, H("fall"), 0.0F, 1.0F);
        x->pk_hi_used = 1;
        return true;
    case UST_SPECIAL_LW:
        // pre 0x91e60: TNT out -> the plate (tapped) or the redstone (held); else the TNT (or its failure)
        if (tnt_out(w, e)) {
            if (!ground) { ult_change_status(w, e, UST_PK_LW_BOMB_FAILURE); return true; }
            ult_change_kinetic(w, e, 6);
            x->si[SI_FRAMES] = (s32)ult_vl(w, e, "param_special_lw", "fuze_frame");
            return true;
        }
        {   // (SPECIAL_LW's pre interrupts into these: PREV_STATUS_KIND stays the status before it, sp_pickel_down 341)
            s32 pp = x->prev_status;
            ult_change_status(w, e, tnt_affordable(w, e) ? UST_PK_LW_BOMB : UST_PK_LW_BOMB_FAILURE);
            x->prev_status = pp;
        }
        return true;
    case UST_PK_LW_BOMB:
        if (!ground) air_special_start(w, e, "param_special_lw");   // (the common special start in the air: the hop, claim ult.pickel.air-special-start)
        else ult_change_kinetic(w, e, 6);
        ult_change_motion(w, e, H(ground ? "special_lw" : "special_air_lw"), 0.0F, 1.0F);
        return true;
    case UST_PK_LW_BOMB_FAILURE:
        ult_change_kinetic(w, e, ground ? 6 : 0);
        ult_change_motion(w, e, H(ground ? "special_lw_failure" : "special_air_lw_failure"), 0.0F, 1.0F);
        return true;
    case UST_PK_LW_PLATE: {
        bool ok = tnt_out(w, e) && x->pk_material[PK_REDSTONE] > 0;
        ult_change_kinetic(w, e, 6);
        ult_change_motion(w, e, H(ok ? "special_lw_end" : "special_lw_end_failure"), 0.0F, 1.0F);
        x->si[SI_MADE] = ok ? 0 : 1;
        return true;
    }
    case UST_PK_ATTACK_AIR_LW_START: dair_enter(w, e); return true;
    case UST_PK_ATTACK_AIR_LW_LOOP:   // START's motion ended on the anvil (claim ult.w52d.anvil-rise: 945 of sp_pickel_steve_air)
        ult_change_kinetic(w, e, 16);   // (no gravity, no air control: the record shows kinetic 16 and gravity 0)
        ult_change_motion(w, e, H("attack_air_lw_fall"), 0.0F, 1.0F);
        return true;
    case UST_PK_ATTACK_AIR_LW_END:   // (the same pre as LOOP's: ground, KT_MOTION)
        ult_change_kinetic(w, e, 16);
        ult_change_motion(w, e, H("attack_air_lw_end"), 0.0F, 1.0F);
        return true;
    default:
        return false;
    }
}

bool ult_pickel_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status == UST_CATCHED_PICKEL_TROLLEY) return true;
    if (!ult_pickel_is(w, e) || ult_lua_owns(w, e, x->status)) return false;
    switch (x->status) {
    case UST_SPECIAL_N: case UST_PK_N2: case UST_PK_N2_SUCCESS: case UST_PK_N2_FAILURE: case UST_PK_RECREATE_TABLE:
    case UST_SPECIAL_S: case UST_PK_S_FAILED: case UST_PK_S_RIDE: case UST_PK_S_DRIVE: case UST_PK_S_JUMP:
    case UST_PK_HI_JUMP: case UST_PK_HI_WAIT: case UST_PK_HI_GLIDING: case UST_PK_HI_LANDING: case UST_PK_HI_FALL:
    case UST_SPECIAL_LW: case UST_PK_LW_BOMB: case UST_PK_LW_BOMB_FAILURE: case UST_PK_LW_PLATE:
    case UST_PK_ATTACK_AIR_LW_START: case UST_PK_ATTACK_AIR_LW_LOOP: case UST_PK_ATTACK_AIR_LW_END:
        return true;
    case UST_PK_N2_CRAFT:   // N2_CRAFT exec 0x6c9c0: the gauge's fill (set_custom_uv_offset before the count), then the craft frame counts down
        craft_gauge_uv(w, e);
        if (x->si[SI_FRAMES] > 0) x->si[SI_FRAMES]--;
        return true;
    default:
        return false;
    }
}

// The FighterSpecializer_Pickel queries the interpreted statuses make (ult_lua_nat.c), answered from the hand port's state (claim ult.pickel.lua-queries).
bool ult_pickel_can_ride(World *w, Entity *e)   // check_material_special_s_generate_trolley: iron for a cart (cart_cost_iron 0x1d09633b0f)
{
    s32 need = (s32)ult_vl(w, e, "param_special_s", "0x1d09633b0f");
    return ult_cext(e)->pk_material[PK_IRON] >= (need > 0 ? need : 1);
}
bool ult_pickel_can_tnt(World *w, Entity *e) { return tnt_affordable(w, e); }   // check_material_special_lw_generate_bomb
bool ult_pickel_find_table(World *w, Entity *e) { return pk_table_near(w, e); }   // is_find_table
// get_generate_material_num(boma, kind): what a tool of that material costs to make (param_craft_data_table's craft amounts; claim ult.pickel.lua-queries)
s32 ult_pickel_generate_num(World *w, const Entity *e, s32 kind) { return craft_cost(w, e, kind); }
f32 ult_pickel_tool_dur(const Entity *e, s32 kind) { return kind >= 0 && kind < PK_NTOOL ? ult_cext(e)->pk_tool_dur[kind] : 0.0F; }   // get_craft_weapon_durability(Fighter&, kind)
f32 ult_pickel_init_dur(World *w, const Entity *e, s32 tool, s32 mat) { return init_durability(w, e, tool, mat); }   // get_init_weapon_durability_param(tool, material)
s32 ult_pickel_tool_mat(const Entity *e, s32 kind) { return kind >= 0 && kind < PK_NTOOL ? ult_cext(e)->pk_tool_mat[kind] : PK_NONE; }   // get_craft_weapon_material_kind(Fighter&, kind)
// The instance works Steve's scripts branch on, which the hand port keeps in its own fields (Steve's entity only: the ids are
// FIGHTER_PICKEL_INSTANCE_WORK_ID_*). Read by the game scripts' conditions here and by the effect scripts' (ult_vfx_cond.c).
bool ult_pickel_script_int(const Entity *e, u32 id, s32 *v)
{
    const UltExt *x = ult_cext(e);
    if (id == 0x100000D0u) *v = held_material(x);                                // INT_HAVE_CRAFT_WEAPON_MATERIAL_KIND
    else if (id == 0x100000D7u) *v = e->situation == SM_GROUND ? 0 : 2;         // INT_SITUATION_KIND (SITUATION_KIND_*)
    else if (id == 0x100000CFu) *v = x->pk_held;                                 // INT_HAVE_CRAFT_WEAPON_KIND
    else return false;
    return true;
}

bool ult_pickel_tool_held(const Entity *e) { return ult_cext(e)->pk_held >= 0; }   // is_have_tool (main 0xf0a980): a tool in the hand
s32 ult_pickel_material_num(const Entity *e, s32 kind) { return kind >= 0 && kind < PK_NMAT ? ult_cext(e)->pk_material[kind] : 0; }   // get_material_num

// ULT_LUA_SPECIALS runs some of Steve's statuses on the interpreter (ult_lua.c in_scope); the rest stay the hand port's until their FighterSpecializer_Pickel natives are
// answered (the TNT's ipairs, the fireworks, the table and the block, the materials' bookkeeping; claim ult.pickel.lua-scope). The interpreter takes: the neutral special on
// the ground when it is plain mining (N, N1 the mining statuses), the side special and the cart's rider statuses (SPECIAL_S, RIDE, DRIVE; the cart itself is
// ult_pickel_obj.c's, read through LinkModule / the accessor natives). The hand port keeps: SPECIAL_N when it is the block (in the air), the table (re-made over him, crafting),
// the up and down specials and everything past them (SPECIAL_S_JUMP, FAILED included).
bool ult_pickel_hand_keeps(World *w, Entity *e, s32 status)
{
    switch (status) {
    case UST_SPECIAL_N: {
        UltExt *x = ult_ext(e);
        if (e->situation != SM_GROUND || x->si[SI_MODE] != 0) return true;   // the block (and its landing on the block it made: sp_pickel_steve_block_mined 728)
        if (x->pk_recreate == 0 && held(e, 0x8)) return true;       // the table re-made
        s32 fr;
        return x->pk_disable_craft <= 0 && pk_table_near(w, e) && x->prev_status != UST_PK_N2_SUCCESS && craft_plan(w, e, &fr);   // crafting
    }
    case UST_SPECIAL_S: case 0x1EE: case 0x1EF: case 0x1F0: case UST_PK_S_RIDE: case UST_PK_S_DRIVE:
    case 0x1F1: case 0x1F2: case 0x1F3: case 0x1F4: case 0x1F5: case 0x1F6: case 0x1F7:   // (the mining stance's jump squat .. landing: the hand port has none of them, the fighter hung in the status; fuzzer stuck_status 497, PB-FZ-C)
        return false;
    case UST_SPECIAL_HI: case UST_PK_HI_JUMP: case UST_PK_HI_WAIT:
        return false;   // (the whole up special is on the interpreter)
    case UST_PK_HI_GLIDING: case UST_PK_HI_LANDING: case UST_PK_HI_FALL: case UST_PK_HI_FALL_SPECIAL:
        return false;
    default:
        return true;
    }
}

// The interpreted route (ULT_LUA_SPECIALS): the lua2cpp status code is the game's, but a few things live in the fighter's C++ (the module
// updates, not in lua2cpp) and are done here, before the status's main.
//  - mining (N1_*, 0x1EE..0x1F0): the special let go, the swing follows through over follow_through_frame frames (fn_24750; claim ult.pickel.follow-through)
bool ult_pickel_uncorrected(World *w, const Entity *e)
{
    s32 s = ult_cext(e)->status;
    if ((s == UST_PK_ATTACK_AIR_LW_START || s == UST_PK_ATTACK_AIR_LW_LOOP || s == UST_PK_ATTACK_AIR_LW_END || s == UST_JUMP_SQUAT) && e->situation == SM_GROUND && pk_forge_carries(w, e)) return true;   // (standing on the falling anvil)
    return (s == UST_PK_S_RIDE || s == UST_PK_S_DRIVE) && ult_pickel_is(w, e) && ult_lua_owns(w, e, s);
}

static void lua_assist(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    // the ride's first rise (RIDE's main sets the lift and GroundModule::correct(NONE)): off the floor, in the air from the next tick (sp_pickel_ground 482: ground false,
    // one jump used) and through the whole ride
    if (ult_pickel_uncorrected(w, e) && e->situation == SM_GROUND && (e->posture.pos.y > e->posture.pos_prev.y + 1e-4F || (x->status == UST_PK_S_RIDE && x->status_frame >= 1))) ult_set_situation(w, e, SM_AIR);   // (also with no floor under the cart: it does not rise, sp_pickel_steve_cart_edge 402)
    // the cart's iron (the game's C++ pays it as the cart is made: the hand port's s_ride_enter does the same)
    if (x->status == UST_PK_S_RIDE && x->status_frame == 0) {
        s32 need = (s32)ult_vl(w, e, "param_special_s", "0x1d09633b0f");
        pk_sub_material(e, PK_IRON, need > 0 ? need : 1);
    }
    // the up special started on the ground sets FIGHTER_PICKEL_STATUS_SPECIAL_HI_FLAG_GROUND_START (the game's C++ pre; kept through the rise, the wings and the glide): the glide then falls by a flat 0.1 a
    // tick (the lua reads the flag: sp_pickel_steve_elytra_ground 353 .. 365, the air-started glides of sp_pickel_steve_block_mined fall by the 0.03 lerp; claim ult.pickel.glide-ground-start)
    if (x->status == UST_SPECIAL_HI && x->status_frame == 0) ult_wk_set_flag(x, 0x21000015u, e->situation == SM_GROUND);
    if (x->status >= 0x1EE && x->status <= 0x1F0) {
        if (!held(e, 0x2)) follow_through(w, e);
        else {
            if (swing_over(w, e) && !x->pk_follow) ult_partial_restart(w, e, 0.0F), mine_fx_swing(w, e);   // the swing again while the special is held (sp_pickel_mine: 80 ticks of a 70-tick hold)
            if (e->situation == SM_GROUND) dig_tick(w, e);   // the dig is the C++ side's (fn_61660): the hand port's count and its yield, over the interpreted status
        }
    }
}

bool ult_pickel_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status == UST_CATCHED_PICKEL_TROLLEY) { pk_catched_main(w, e); return true; }
    if (!ult_pickel_is(w, e)) return false;
    if (ult_lua_owns(w, e, x->status)) {   // the interpreter's statuses: only what the game's C++ does around them (lua_assist)
        lua_assist(w, e);
        return false;
    }
    bool air = e->situation != SM_GROUND;
    switch (x->status) {
    case UST_SPECIAL_N:
        block_main(w, e);   // (the air's Create Block; mining is the movement statuses' overlay)
        return true;
    case UST_PK_N2: case UST_PK_N2_CRAFT: craft_main(w, e); return true;
    case UST_PK_N2_SUCCESS: case UST_PK_N2_FAILURE: case UST_PK_RECREATE_TABLE:
        if (x->status == UST_PK_N2_SUCCESS && (s32)x->status_frame == (s32)sn(w, e, "craft_success_effect_frame")) craft_fx(w, e, false);
        if (air) { change(e, UST_FALL); return true; }
        if (x->motion_ended) change(e, UST_WAIT);
        return true;
    case UST_SPECIAL_S: change(e, UST_PK_S_RIDE); return true;   // (SPECIAL_S's loop 0x4c2c0: RIDE at once)
    case UST_PK_S_FAILED: s_failed_main(w, e); return true;
    case UST_PK_S_RIDE: s_ride_main(w, e); return true;
    case UST_PK_S_DRIVE: s_drive_main(w, e); return true;
    case UST_PK_S_JUMP: s_jump_main(w, e); return true;
    case UST_PK_HI_JUMP:   // HI_JUMP's loop 0x49be0: the motion's script flag (0x21000014, frame 5) sends it to HI_WAIT (sp_pickel_down 641 .. 646)
        if (!air) { change(e, UST_LANDING_LIGHT); return true; }
        if (ult_sflag(x, 0x14) || x->status_frame >= 5) change(e, UST_PK_HI_WAIT);
        return true;
    case UST_PK_HI_WAIT: hi_wait_main(w, e); return true;
    case UST_PK_HI_GLIDING: hi_gliding_main(w, e); return true;
    case UST_PK_HI_LANDING: hi_landing_main(w, e); return true;
    case UST_PK_HI_FALL:
        // fn_43a10(0, 7): the glide's pitch eases back over 7 frames
        for (s32 k = 0; k < 3; k++) {
            s32 left = 7 - (s32)x->status_frame;
            x->rot[k] = left > 0 ? x->rot[k] - x->rot[k] / (f32)left : 0.0F;
        }
        if (!air) { change(e, UST_LANDING); return true; }
        if (ult_cliff_check(w, e)) return true;
        if (ult_air_checks(w, e)) return true;
        return true;
    case UST_SPECIAL_LW:
        // SPECIAL_LW's loop 0x7f400: released within fuze_frame -> the plate; held -> the redstone (LW_WAIT)
        if (air) { change(e, UST_PK_LW_BOMB_FAILURE); return true; }
        if (x->si[SI_FRAMES] > 0) {
            x->si[SI_FRAMES]--;
            if (!held(e, 0x2)) change(e, UST_PK_LW_PLATE);
            return true;
        }
        if (x->pk_material[PK_REDSTONE] > 0) {
            redstone_start(w, e);
            change(e, UST_WAIT);
        } else {
            change(e, UST_PK_LW_PLATE);
        }
        return true;
    case UST_PK_LW_BOMB: lw_bomb_main(w, e); return true;
    case UST_PK_LW_BOMB_FAILURE:
        if (x->motion_ended) change(e, air ? UST_FALL : UST_WAIT);
        return true;
    case UST_PK_LW_PLATE: lw_plate_main(w, e); return true;
    case UST_PK_ATTACK_AIR_LW_START: dair_main(w, e); return true;
    case UST_PK_ATTACK_AIR_LW_LOOP: dair_loop_main(w, e); return true;
    case UST_PK_ATTACK_AIR_LW_END: dair_end_main(w, e); return true;
    default:
        return false;
    }
}

void ult_pickel_exit(World *w, Entity *e, s32 status, s32 next)
{
    if (status == UST_CATCHED_PICKEL_TROLLEY) { pk_catched_exit(w, e); return; }
    if (!ult_pickel_is(w, e)) return;
    UltExt *x = ult_ext(e);
    // the cart drives on empty when he leaves it any way but the jump (a hit, a KO)
    if ((status == UST_PK_S_DRIVE || status == UST_PK_S_RIDE) && next != UST_PK_S_DRIVE && next != UST_PK_S_JUMP) {
        Entity *cart = pk_cart_of(w, e);
        if (cart) pk_cart_leave(w, cart);
    }
    if (status == UST_PK_HI_GLIDING || (status == UST_PK_HI_WAIT && next != UST_PK_HI_GLIDING)) glide_end(w, e);
    if ((status == UST_PK_N2_CRAFT && next != UST_PK_N2_SUCCESS) || status == UST_PK_N2_SUCCESS) craft_fx(w, e, false);   // (a cancelled craft, a success cut short: our reading, not in the recordings)
    // the anvil unlinked (START's end unless into LOOP, LOOP's unless into END, END's): it falls on alone. A jump squat
    // taken on it keeps him standing on it until he leaves the ground (ult_pickel_obj.c forge_collide; the game's anvil
    // is a floor he stands on, ours carries him)
    if ((status == UST_PK_ATTACK_AIR_LW_START && next != UST_PK_ATTACK_AIR_LW_LOOP) || (status == UST_PK_ATTACK_AIR_LW_LOOP && next != UST_PK_ATTACK_AIR_LW_END) ||
        status == UST_PK_ATTACK_AIR_LW_END) {
        Entity *f = pk_forge_of(w, e);
        if (f && next != UST_JUMP_SQUAT) pk_forge_leave(w, f);
        x->pk_forge = SM_NO_ENTITY;
        if (next != UST_JUMP_SQUAT && status != UST_PK_ATTACK_AIR_LW_START) x->pk_jump_backup = 0;   // (LOOP's / END's end: JUMP_COUNT_BACKUP 0 unless into a jump squat)
    }
    (void)next;
}

// After a status change's set-up (ult_change_status): an aerial jump taken building rises x
// jump_speed_y_mul_continual (fn_55120 with STATUS_KIND_INTERRUPT N3_JUMP_AERIAL).
void ult_pickel_entered(World *w, Entity *e, s32 status)
{
    if (!ult_pickel_is(w, e)) return;
    UltExt *x = ult_ext(e);
    if (status >= 0x1EE && status <= 0x1F0 && ult_lua_owns(w, e, status)) {   // (lua_assist: a new dig, the tool in hand)
        x->pk_follow = 0;
        if (x->pk_dig_len <= 0 || x->prev_status < 0x1EE || x->prev_status > 0x1F0) dig_start(w, e);
        if (x->prev_status < 0x1EE || x->prev_status > 0x1F0) mine_fx_swing(w, e);   // (the first swing)
        x->pk_held = (s8)x->pk_dig_tool;
    }
    // LANDING pre 0x8b800 / LANDING_FALL_SPECIAL pre 0x8c0f0: STATUS_LANDING_FLAG_HIGH_PLACE (0x21000013) from LANDING_HIGH_PLACE_FRAME >=
    // landing_high_place_frame (not from a ladder); sound_landingheavy / _landingfallspecial play the fall-damage sound with it
    // a jump off the anvil (a squat taken in the down air's LOOP / END) uses the jumps he had when he made it: the game's JUMP shows jumps 2 off an
    // anvil made after a double jump (the 2026-12-08 check of a down air off the ledge, 428), so no aerial jump is left (claim ult.pickel.dair-jump)
    if (status == UST_JUMP && x->pk_jump_backup) {
        if (x->prev_status == UST_JUMP_SQUAT && x->jump_count < x->pk_jump_backup) x->jump_count = x->pk_jump_backup;
        x->pk_jump_backup = 0;
    }
    if (status != UST_JUMP_SQUAT && status != UST_JUMP && (status < UST_PK_ATTACK_AIR_LW_START || status > UST_PK_ATTACK_AIR_LW_END)) x->pk_jump_backup = 0;
    if (status == UST_LANDING || status == UST_LANDING_FALL_SPECIAL)
        (void)ult_wk_set_flag(x, 0x21000013u, x->pk_high_frame >= (s32)pp(w, e, "landing_high_place_frame"));
    if (status == UST_JUMP_AERIAL && x->pk_ov == PK_OV_BUILD) x->pk_n3_jump = 1;
    if (status == UST_JUMP_AERIAL && x->pk_n3_jump && x->en[ULT_KE_GRAVITY].speed[1] > 0.0F)
        x->en[ULT_KE_GRAVITY].speed[1] *= sn(w, e, "jump_speed_y_mul_continual");
    // ATTACK_AIR main 0x77c00: the forward and back airs' upper body (attack_air_f/b_upper, or _arm with a tool in hand
    // as it starts: is_have_tool) over the aerial (no part animcmd)
    if (status == UST_ATTACK_AIR && (x->air_kind == 1 || x->air_kind == 2)) {
        bool tool = x->pk_held >= 0;
        ult_partial_add(w, e, H(x->air_kind == 1 ? (tool ? "attack_air_f_arm" : "attack_air_f_upper") : (tool ? "attack_air_b_arm" : "attack_air_b_upper")),
                        0.0F, 1.0F, false);
    }
}

// The interpreted mining stance's jump and fall (N1_JUMP_SQUAT .. N1_LANDING, 0x1F1 .. 0x1F7: the lua's) go on to the block-building statuses (N3_WAIT .. N3_LANDING_LIGHT, 0x1FC .. 0x205)
// when the special is held in the air past count_to_generate_pickelobject (the game's sp_pickel_pt1221_tower 312: JUMP -> N3_FALL). Neither side had those: the fighter stayed in N3_FALL
// for good, its motion the jump's, standing on the floor after he fell off his block (the playtest of 2026-12-21, steve-fox 2). They are the hand port's block: in the air the air
// cast (SPECIAL_N's block_enter, its landing and its tower), on the floor Wait. Claim ult.pickel.n3-redirect
s32 ult_pickel_n3_redirect(World *w, Entity *e, s32 status)
{
    if (status < 0x1FC || status > 0x205 || !ult_pickel_is(w, e)) return status;
    return e->situation == SM_GROUND ? UST_WAIT : UST_SPECIAL_N;
}

// The HUD's names for his statuses (ult_game.c ult_status_label).
const char *ult_pickel_status_label(s32 status)
{
    static const struct { s32 id; const char *n; } kN[] = {
        { UST_PK_ATTACK_AIR_LW_START, "PICKEL_ATTACK_AIR_LW_START" }, { UST_PK_N2, "PICKEL_SPECIAL_N2" }, { UST_PK_N2_CRAFT, "PICKEL_SPECIAL_N2_CRAFT" },
        { UST_PK_N2_SUCCESS, "PICKEL_SPECIAL_N2_SUCCESS" }, { UST_PK_N2_FAILURE, "PICKEL_SPECIAL_N2_FAILURE" },
        { UST_PK_S_FAILED, "PICKEL_SPECIAL_S_FAILED" }, { UST_PK_S_RIDE, "PICKEL_SPECIAL_S_RIDE" }, { UST_PK_S_DRIVE, "PICKEL_SPECIAL_S_DRIVE" },
        { UST_PK_S_JUMP, "PICKEL_SPECIAL_S_JUMP" }, { UST_PK_HI_JUMP, "PICKEL_SPECIAL_HI_JUMP" }, { UST_PK_HI_WAIT, "PICKEL_SPECIAL_HI_WAIT" },
        { UST_PK_HI_GLIDING, "PICKEL_SPECIAL_HI_GLIDING" }, { UST_PK_HI_LANDING, "PICKEL_SPECIAL_HI_LANDING" },
        { UST_PK_HI_FALL, "PICKEL_SPECIAL_HI_FALL" }, { UST_PK_LW_BOMB, "PICKEL_SPECIAL_LW_BOMB" },
        { UST_PK_LW_BOMB_FAILURE, "PICKEL_SPECIAL_LW_BOMB_FAILURE" }, { UST_PK_LW_PLATE, "PICKEL_SPECIAL_LW_PLATE" },
        { UST_PK_RECREATE_TABLE, "PICKEL_RECREATE_TABLE" }, { UST_CATCHED_PICKEL_TROLLEY, "CATCHED_PICKEL_TROLLEY" },
    };
    for (u32 i = 0; i < SM_ARRAY_COUNT(kN); i++)
        if (kN[i].id == status) return kN[i].n;
    return NULL;
}
