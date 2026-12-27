// ult_vfx_pbn2.c — see ult_vfx_pbn2.h. Presentation only.
#include "ult_vfx_pbn2.h"

#include <string.h>

#include "sm_world.h"
#include "ult_game.h"
#include "ult_work.h"

// The executable's Kirby copy table (13.0.2 main, two arrays of five name pointers a fighter: up to four model folders under
// fighter/kirby/model/, then the fighter's folder name; the base roster in kind order, the DLC fighters after). The first folder is the
// one he wears (the copy hat: a cap, helmet, ears, hair, a mask, a backpack, or for some a whole body fitted to his skeleton,
// "_fitkirby"); the others (swords, guns, a pan, a wand, a cannon ...) are held in the copied special only and are not listed here.
// Tier 2 (read from the executable's data; claim ult.kirby.copy-hat-table).
static const struct { const char *donor, *hat; } kHat[] = {
    { "mario", "copy_mario_cap" },           { "donkey", "copy_donkey_cap" },          { "link", "copy_link_cap" },
    { "samus", "copy_samus_helmet" },        { "samusd", "copy_samusd_helmet" },       { "yoshi", "copy_yoshi_cap" },
    { "fox", "copy_fox_ear" },               { "pikachu", "copy_pikachu_cap" },        { "luigi", "copy_luigi_cap" },
    { "ness", "copy_ness_cap" },             { "captain", "copy_captain_helmet" },     { "purin", "copy_purin_parts" },
    { "peach", "copy_peach_cap" },           { "daisy", "copy_daisy_cap" },            { "koopa", "copy_koopa_cap" },
    { "sheik", "copy_sheik_cap" },           { "zelda", "copy_zelda_cap" },            { "mariod", "copy_mariod_parts" },
    { "pichu", "copy_pichu_cap" },           { "falco", "copy_falco_fitkirby" },       { "marth", "copy_marth_cap" },
    { "lucina", "copy_lucina_mask" },        { "younglink", "copy_younglink_cap" },    { "ganon", "copy_ganon_cap" },
    { "mewtwo", "copy_mewtwo_cap" },         { "roy", "copy_roy_cap" },                { "chrom", "copy_chrom_cap" },
    { "gamewatch", "copy_gamewatch_fitkirby" }, { "metaknight", "copy_metaknight_mask" }, { "pit", "copy_pit_parts" },
    { "pitb", "copy_pitb_parts" },           { "szerosuit", "copy_szerosuit_hair" },   { "wario", "copy_wario_helmet" },
    { "snake", "copy_snake_cap" },           { "ike", "copy_ike_cap" },                { "pzenigame", "copy_pzenigame_cap" },
    { "pfushigisou", "copy_pfushigisou_cap" }, { "plizardon", "copy_plizardon_cap" },  { "diddy", "copy_diddy_cap" },
    { "lucas", "copy_lucas_cap" },           { "sonic", "copy_sonic_cap" },            { "dedede", "copy_dedede_crown" },
    { "pikmin", "copy_pikmin_fitkirby" },    { "lucario", "copy_lucario_cap" },        { "robot", "copy_robot_goggle" },
    { "toonlink", "copy_toonlink_cap" },     { "wolf", "copy_wolf_cap" },              { "murabito", "copy_murabito_cap" },
    { "rockman", "copy_rockman_fitkirby" },  { "wiifit", "copy_wiifit_fitkirby" },     { "rosetta", "copy_rosetta_cap" },
    { "littlemac", "copy_littlemac_cap" },   { "gekkouga", "copy_gekkouga_cap" },      { "palutena", "copy_palutena_cap" },
    { "pacman", "copy_pacman_fitkirby" },    { "reflet", "copy_reflet_cap" },          { "shulk", "copy_shulk_parts" },
    { "koopajr", "copy_koopajr_cap" },       { "duckhunt", "copy_duckhunt_parts" },    { "ryu", "copy_ryu_cap" },
    { "ken", "copy_ken_cap" },               { "cloud", "copy_cloud_cap" },            { "kamui", "copy_kamui_cap" },
    { "bayonetta", "copy_bayonetta_cap" },   { "inkling", "copy_inkling_cap" },        { "ridley", "copy_ridley_cap" },
    { "simon", "copy_simon_cap" },           { "richter", "copy_richter_cap" },        { "krool", "copy_krool_cap" },
    { "shizue", "copy_shizue_cap" },         { "gaogaen", "copy_gaogaen_cap" },        { "miifighter", "copy_mii_parts" },
    { "miiswordsman", "copy_mii_parts" },    { "miigunner", "copy_mii_parts" },        { "popo", "copy_popo_cap" },
    { "nana", "copy_popo_cap" },
    // the DLC fighters' array
    { "packun", "copy_packun_cap" },         { "jack", "copy_jack_mask" },             { "brave", "copy_brave_cap" },
    { "buddy", "copy_buddy_bag" },           { "dolly", "copy_dolly_cap" },            { "master", "copy_master_cap" },
    { "tantan", "copy_tantan_cap" },         { "pickel", "copy_pickel_fitkirby" },     { "edge", "copy_edge_cap" },
    { "eflame", "copy_eflame_cap" },         { "elight", "copy_elight_cap" },          { "demon", "copy_demon_fitkirby" },
    { "trail", "copy_trail_cap" },
};

const char *ult_kirby_copy_hat(const char *donor)
{
    if (!donor) return NULL;
    for (u32 i = 0; i < sizeof kHat / sizeof *kHat; i++)
        if (!strcmp(kHat[i].donor, donor)) return kHat[i].hat;
    return NULL;
}

// lua2cpp_kirby (status code; claim ult.kirby.stone-model):
// - SPECIAL_LW main makes the STONE article hidden; its exec, once the script's FLAG_STONE_BLINK_ONOFF is on (frame 5 on the ground, 10 in
//   the air), shows the stone (and hides Kirby) when counter / 4 > counter % 4, then counts the frame: Kirby, Kirby x3, stone, Kirby x3, stone
//   x2, Kirby x2, stone x3, Kirby, then stone for good from the 16th frame;
// - STONE_STONE init shows the stone for its whole status (fn_fbe0(true)); STONE_END main removes the article and shows Kirby.
// - The stone article's DUMMY main shows the option of group_stone that IW_INT_PREV_STONE (drawn at random in SPECIAL_LW init: (prev + 1 + rand(4)) % 6) picks
//   (ult_kirby_stone_mesh).
enum { K_SPECIAL_LW = 0x1DF, K_STONE_STONE = 0x1FF };
enum { K_IW_PREV_STONE = 0x100000FB, K_SW_BLINK_ONOFF = 0x2100000D, K_SW_BLINK_COUNTER = 0x11000008 };

s32 ult_kirby_stone_shown(const struct World *w, const struct Entity *e)
{
    const UltChar *c = ult_char(w, e);
    if (!c || !c->base.name || strcmp(c->base.name, "kirby")) return -1;
    const UltExt *x = ult_cext(e);
    if (x->status != K_SPECIAL_LW && x->status != K_STONE_STONE) return -1;
    s32 kind = 0;
    if (!ult_wk_get_int(x, K_IW_PREV_STONE, &kind) || kind < 0 || kind > 5) kind = 0;
    if (x->status == K_STONE_STONE) return kind;
    bool on = false;
    s32 n = 0;
    if (!ult_wk_get_flag(x, K_SW_BLINK_ONOFF, &on) || !on || !ult_wk_get_int(x, K_SW_BLINK_COUNTER, &n)) return -1;
    const s32 k = n - 1;   // (the exec tests the counter, then counts: the state after the tick is one past the value tested)
    return k >= 0 && k / 4 > k % 4 ? kind : -1;
}

// The kind's meshes in fighter/kirby/model/stone. Neither the lifted option table nor the FIGHTER_KIRBY_STONE_KIND_* names (100T 0, IRONBALL 1, DOSUN 2, KIRBY 3, PPON 4,
// TBOX 5) give the bodies the game shows: four recorded stones (k_stone4, the sim's draws 2, 4, 0, 2 with the probe's seed, its rng agreeing with the game's) showed the
// spiked ball (mesh BodyStoneHammer), the 100t weight, the pink block with a face (BodyStonePPon) and the spiked ball again. Kinds 1, 3, 5 never came up (the draw
// was 1 each time): their bodies are the three meshes left, Kirby's rock and the treasure box by the constants' names (3, 5) and the Thwomp (1). Tier 3 / unverified.
const char *ult_kirby_stone_mesh(s32 kind)
{
    static const char *const kMesh[6] = { "BodyStonePPon", "BodyStoneDosun", "BodyStoneHammer", "BodyStoneKirby", "BodyStone100t", "BodyStoneTBox" };
    return kind >= 0 && kind < 6 ? kMesh[kind] : NULL;
}

// lua2cpp_yoshi SPECIAL_S family (claim ult.yoshi.egg-roll-model): the script turns FLAG_DISP_EGG on at the start's frame 9 and FLAG_HIDE_EGG on
// at the end's frame 13; while either is on, the exec (fn_a680) steps STATUS_SPECIAL_S_WORK_INT_DISP_INDEX through a 14-entry table of
// body_normal / body_egg (the shell blinks in, or out), then turns the flags off and leaves the last option shown. LOOP / TURN init set body_egg.
// SPECIAL_AIR_S_JUMP (the hop between the start and the roll, sp_yoshi_ground 501 .. 510) runs the same exec: the shell stays unless a blink is on.
// Approximation: the hide blinks the same table with the options swapped (its stepping is not read).
enum { Y_SPECIAL_S = 0x1DD, Y_S_LOOP = 0x1E3, Y_S_END = 0x1E4, Y_S_TURN = 0x1E5, Y_S_AIR_JUMP = 0x1E6 };
enum { Y_SW_DISP_EGG = 0x2100000D, Y_SW_HIDE_EGG = 0x2100000E, Y_SW_DISP_INDEX = 0x11000005 };

bool ult_yoshi_egg_roll(const struct World *w, const struct Entity *e)
{
    static const u8 kTable[14] = { 0, 1, 0, 0, 0, 1, 1, 0, 0, 1, 1, 1, 0, 1 };   // 1 body_egg
    const UltChar *c = ult_char(w, e);
    if (!c || !c->base.name || strcmp(c->base.name, "yoshi")) return false;
    const UltExt *x = ult_cext(e);
    if (x->status == Y_S_LOOP || x->status == Y_S_TURN) return true;
    if (x->status != Y_SPECIAL_S && x->status != Y_S_END && x->status != Y_S_AIR_JUMP) return false;
    bool disp = false, hide = false;
    s32 idx = -1;
    (void)ult_wk_get_flag(x, Y_SW_DISP_EGG, &disp);
    (void)ult_wk_get_flag(x, Y_SW_HIDE_EGG, &hide);
    (void)ult_wk_get_int(x, Y_SW_DISP_INDEX, &idx);
    if ((disp || hide) && idx >= 0 && idx < 14) return hide ? !kTable[idx] : kTable[idx] != 0;
    if (x->status == Y_S_AIR_JUMP) return true;
    return x->status == Y_SPECIAL_S ? x->frame >= 9.0F : x->frame < 13.0F;
}
