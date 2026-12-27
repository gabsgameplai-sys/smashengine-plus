// ult_pickel.h — Steve (Ultimate kind "pickel"): what his fighter code (ult_ft_pickel.c) and his objects
// (ult_pickel_obj.c: the block, the crafting table, the TNT and its pressure plate, the minecart, the anvil)
// share. Not a public interface: the rest of the module goes through ult_status.h / ult_article.h.
//
// Where the rules come from (research/fighters/steve.md, claims ult.pickel.*): lua2cpp_pickel.nro's status
// code and article agents, lifted with tools/ultimate_lift.py (`status`; the function addresses cited below are
// that dump's), main's FighterSpecializer_Pickel / app::pickelobject (`native`), and vl.prc's params.
#pragma once
#include "ult_article.h"
#include "ult_hit.h"
#include "ult_status.h"

// FighterPickelMaterialKind
enum { PK_DIRT, PK_WOOD, PK_STONE, PK_IRON, PK_GOLD, PK_REDSTONE, PK_DIAMOND, PK_NMAT, PK_NONE = -1 };
// FighterPickelCraftWeaponKind
enum { PK_SWORD, PK_AXE, PK_PICK, PK_SHOVEL, PK_NTOOL };
// STATUS_SPECIAL_N2_CRAFT_STATUS_*
enum { PK_CRAFT_FAILURE, PK_CRAFT_GENERATE, PK_CRAFT_VERSION_UP, PK_CRAFT_REPAIR };
// UltExt.pk_ov: the special's part that rides on the movement statuses (the game's N1 / N3 / LW_WAIT variants)
enum { PK_OV_NONE, PK_OV_MINE, PK_OV_BUILD, PK_OV_REDSTONE, PK_OV_ATTACK };
// UltExt.pk_atk: the ATTACK variants' swing (fn_83750: attack_s3_s; IW_FLAG_ATTACK_HI3 attack_hi3; IW_FLAG_ATTACK_AIR_HI
// attack_air_hi_upper)
enum { PK_ATK_S3, PK_ATK_HI3, PK_ATK_AIR_HI };
// Piece.kind of Steve's pieces (their game kinds)
enum {
    PK_PIECE_BLOCK = 0x1AE,   // ITEM_KIND_PICKELOBJECT
    PK_PIECE_TNT = 0x1AF,     // ITEM_KIND_PICKELBOMB
    PK_PIECE_PLATE = 0x233,   // WEAPON_KIND_PICKEL_PLATE
    PK_PIECE_TABLE = 0x235,   // WEAPON_KIND_PICKEL_TABLE
    PK_PIECE_CART = 0x231,    // the minecart's body (what hits strike: its HP)
    PK_PIECE_ANVIL = 0x238,   // the landed anvil's top
};
#define PK_CELL 10.0F         // groundconfig.prc cell_size

static inline f32 pk_vl(World *w, const Entity *e, const char *g, const char *n) { return ult_vl(w, e, g, n); }

// --- ult_ft_pickel.c ---
void pk_add_material(World *w, Entity *e, s32 kind, s32 n);
void pk_sub_material(Entity *e, s32 kind, s32 n);
// The fighter that owns a piece (its owner slot, still the same entity), NULL none.
Entity *pk_piece_owner(World *w, const Piece *p);

// --- ult_pickel_obj.c ---
// A piece of Steve's by (slot, serial): NULL when gone or reused.
Piece *pk_piece(World *w, s32 slot, u32 serial);
// The floor straight below (x, y) within `depth` (the running game's view; pieces included, the piece `skip`
// excluded): its height, -1 when none.
bool pk_floor_below(World *w, f32 x, f32 y, f32 depth, s32 skip, f32 *fy);
// Is there stage collision (a wall or a solid line) crossing the segment a -> b?
bool pk_blocked(World *w, Vec2 a, Vec2 b, s32 skip);
// The crafting table: made dropping from (x, y) (it falls to the floor), broken; is one within reach of e
// (find_table: its area against Steve's).
s32 pk_table_spawn(World *w, Entity *e, f32 x, f32 y);
void pk_table_break(World *w, Entity *e);
bool pk_table_near(World *w, Entity *e);
// TNT (param_pickelbomb) at bottom centre p (dropping when in the air); the pressure plate at x on the floor,
// linked to e's TNT. -1 / false when not made.
s32 pk_tnt_spawn(World *w, Entity *e, Vec2 p);
bool pk_plate_spawn(World *w, Entity *e, f32 x, f32 y);
// TNT piece `slot` as a jostle body (box x lo..hi, y ylo..yhi; falling: state 3). false when the slot is not a TNT.
bool pk_tnt_jostle_body(const World *w, s32 slot, f32 *lo, f32 *hi, f32 *ylo, f32 *yhi, bool *falling);
bool ult_pk_blast_spares(const World *w, const Entity *atk, const Entity *vic);   // the TNT's blast does not hit the fighter who pressed its plate while his stop lasts
// The minecart (WEAPON_KIND_PICKEL_TROLLEY) e rides / left: its handle's entity, NULL none.
Entity *pk_cart_of(World *w, Entity *e);
// Steve leaves his cart (the special's jump; a hit; anything else): it drives on empty.
void pk_cart_leave(World *w, Entity *cart);
void pk_cart_preview(World *w, Entity *cart, Entity *owner);   // (the record the rider enters DRIVE: ult_pickel_status_change)
f32 pk_cart_speed(const Entity *cart);
bool pk_cart_jump_ready(const Entity *cart);
// The anvil e rides (FIGHTER_PICKEL_LINK_NO_FORGE), NULL none.
Entity *pk_forge_of(World *w, Entity *e);
void pk_forge_leave(World *w, Entity *forge);
// A falling anvil carries e (its rider, not yet landed): the ground pass leaves him to it.
bool pk_forge_carries(World *w, const Entity *e);
// The down throw's anvil (THROW_FLAG_FORGE_GENERATE_ENABLE): with the iron, spent, it drops on the held fighter.
void pk_throw_forge(World *w, Entity *e);
// A fighter held in a cart (any Ultimate fighter; FIGHTER_STATUS_KIND_CATCHED_PICKEL_TROLLEY).
void pk_catched_enter(World *w, Entity *v);
void pk_catched_main(World *w, Entity *v);
void pk_catched_exit(World *w, Entity *v);
bool ult_pickel_block_held(const Entity *e);   // holding the special on the block he made (N3_WAIT)
void ult_pickel_block_recast(World *w, Entity *e);   // the held cast made the block again (its HP ran out)
