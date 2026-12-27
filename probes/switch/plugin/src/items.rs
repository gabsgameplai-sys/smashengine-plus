//! Weapons (articles) as the top-level `items` list (probes/TRACE.md §2.2), and each fighter's
//! reflector (NOTES.md "Weapons"). Weapons are found by their battle object ids (`weapons`): a shot
//! bullet is no longer in its fighter's ArticleModule.
use std::fmt::Write as _;
use std::sync::Mutex;

use smash::app::lua_bind::*;
use smash::app::{self, BattleObjectModuleAccessor};
use smash::lib::lua_const::*;

use crate::util::jf;

type Boma = *mut BattleObjectModuleAccessor;

#[allow(improper_ctypes)]
extern "C" {
    // a phx::Vector3f in a q register (the crate declares it u64)
    #[link_name = "\u{1}_ZN3app8lua_bind36ReflectorModule__get_center_pos_implEPNS_26BattleObjectModuleAccessorEii"]
    fn reflector_center(b: Boma, id: i32, group: i32) -> core::arch::aarch64::float32x4_t;
    // the multipliers return a float (the crate declares u64)
    #[link_name = "\u{1}_ZN3app8lua_bind36ReflectorModule__get_attack_mul_implEPNS_26BattleObjectModuleAccessorEi"]
    fn reflector_attack_mul(b: Boma, group: i32) -> f32;
    #[link_name = "\u{1}_ZN3app8lua_bind35ReflectorModule__get_speed_mul_implEPNS_26BattleObjectModuleAccessorEi"]
    fn reflector_speed_mul(b: Boma, group: i32) -> f32;
    #[link_name = "\u{1}_ZN3app8lua_bind34ReflectorModule__get_life_mul_implEPNS_26BattleObjectModuleAccessorEi"]
    fn reflector_life_mul(b: Boma, group: i32) -> f32;
}

/// A weapon in play this tick.
#[derive(Clone, Copy)]
pub struct Weapon {
    /// the trace's item id: the weapon's spawn ordinal in this run (0, 1, ... in the order weapons are
    /// first seen; two first seen on one tick by battle object id). Presentation-only kinds (the
    /// blaster gun) count separately from 1000, so the ordinals of the ones a sim models line up.
    pub id: u32,
    /// the battle object id (x.ultimate.object_id; the game reuses them)
    pub oid: u32,
    pub boma: Boma,
    /// the port of the fighter that made it (WEAPON_INSTANCE_WORK_ID_INT_ACTIVATE_FOUNDER_ID)
    pub spawner: usize,
    /// the port its hits are credited to now (the fighter of its TeamModule team; a reflect changes
    /// it; the spawner when none matches)
    pub owner: usize,
}

/// Which article ids each fighter kind's weapons use (FIGHTER_<KIND>_GENERATE_ARTICLE_*); only the
/// fighters with traced projectiles.
fn article_ids(kind: &str) -> &'static [i32] {
    match kind {
        // FIGHTER_FOX_GENERATE_ARTICLE_BLASTER (0), _BLASTER_BULLET (1), _ILLUSION (2)
        "fox" => &[0, 1, 2],
        // FIGHTER_ROCKMAN_GENERATE_ARTICLE_METALBLADE (0x10): Mega Man's neutral special. Its battle object is outside the scanned pattern (id 0x40000000 in sp_rockman_buster)
        // and the ArticleModule holds it through its flight, so it is followed from there
        "rockman" => &[0x10],
        // FIGHTER_LINK_GENERATE_ARTICLE_LINKBOMB (8): the bomb is an ITEM (ITEM_KIND_LINKBOMB 0x78), also followed through the ArticleModule
        "link" => &[8],
        // FIGHTER_TOONLINK_GENERATE_ARTICLE_TOONLINKBOMB (8): ITEM_KIND_TOONLINKBOMB 0x7B, the same
        "toonlink" => &[8],
        // FIGHTER_BUDDY_GENERATE_ARTICLE_BULLET (5), _BUDDYBOMB (9); _EDGE_ (FIRE 0, FLASH 1, FLARE1 2, FLAREDUMMY 3, BACKGROUND 4); _PACMAN_ (ESA 0, TRAMPOLINE 1, FIREHYDRANT 2, BIGPACMAN 3, ARTISTICPOINT 4, FAIRY 5);
        // _ELIGHT_ (ESWORD 0, BUNSHIN 1, EXPROSIVESHOT 2, SPREADBULLET 3, METEOR 4, BEAM 5, DIVER 6, WINDUMMY 7)
        "buddy" => &[5, 9],
        "edge" => &[0, 1, 2, 3, 4],
        "pacman" => &[0, 1, 2, 3, 4, 5],
        "elight" => &[0, 1, 2, 3, 4, 5, 6, 7],
        // wave 7: FIGHTER_PACKUN_GENERATE_ARTICLE_SPIKEBALL (0, Ptooie's ball: held above the plant while the button is held), _POISONBREATH (1), _MARIO (2), _BOSSPACKUN (3)
        "packun" => &[0, 1, 2, 3],
        // w26e: Kirby's copy abilities keep the donor's articles in his FIGHTER_KIRBY_GENERATE_ARTICLE_RESERVE1 .. 24 (0 .. 0x17) slots
        "kirby" => &[0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23],
        _ => &[],
    }
}

/// An ITEM-category object's kind (battle object 0x4xxxxxxx): ITEM_KIND_* values overlap the WEAPON_KIND_* ones (0x85 is Falco's laser and Pac-Man's cherry)
fn item_kind_name(k: i32) -> Option<&'static str> {
    Some(match k {
        0x85 => "pacman_cherry",
        0x86 => "pacman_strawberry",
        0x87 => "pacman_orange",
        0x88 => "pacman_apple",
        0x89 => "pacman_melon",
        0x8A => "pacman_boss",
        0x8B => "pacman_bell",
        0x8C => "pacman_key",
        // wave 4 (20a): Snake's grenade and C-box, Villager's fruit, Wario's bike (the item the down special leaves behind) and its parts
        0x94 => "murabito_fruit",
        0x96 => "snake_grenade",
        0x97 => "snake_cbox",
        0x7C => "wario_bike",
        0x7D => "wario_bike_a",
        0x7E => "wario_bike_b",
        0x7F => "wario_bike_c",
        0x80 => "wario_bike_d",
        0x81 => "wario_bike_e",
        // wave 6 (22a): Diddy's peanut, Simon's and Richter's holy water, Wii Fit's ball, Young Link's bomb
        0x77 => "diddy_peanuts_item",
        0x9A => "simon_holywater",
        0x9B => "richter_holywater",
        0x8F => "wiifit_ball",
        0x98 => "younglink_bomb",
        0x92 => "mechakoopa",   // wave 24e: Bowser Jr.'s Mecha Koopa (an item: the down special)
        // wave 14e: Sheik's Burst Grenade, Peach's and Daisy's turnips, a Link arrow item
        0x79 => "peachdaikon",
        0x82 => "explosionbomb",
        0x99 => "daisydaikon",
        0x9c => "linkarrow",
        // wave 32a: Steve's TNT (pickelbomb) and block (pickelobject)
        0x1ae => "pickelobject",
        0x1af => "pickelbomb",
        // PB-U-ITEMS: items other fighters pick up (ITEM_KIND_BANANA, _KROOLCROWN; the Metal Blade 0x8E resolves through the weapon table's name)
        0x41 => "banana",
        0x95 => "kroolcrown",
        // R4-U-ITEMS: Robin's spent tome and Levin Sword thrown away, Villager's Timber wood (ITEM_KIND_BOOK, _THUNDERSWORD, _WOOD)
        0x83 => "book",
        0x84 => "thundersword",
        0x93 => "wood",
        _ => return None,
    })
}

/// The name of the object's kind: items by their own table first, then the weapons'.
pub fn object_kind_name(id: u32, k: i32) -> Option<&'static str> {
    if id >> 28 == 4 {
        if let Some(n) = item_kind_name(k) {
            return Some(n);
        }
    }
    weapon_kind_name(k)
}

pub fn weapon_kind_name(k: i32) -> Option<&'static str> {
    Some(match k {
        0x59 => "fox_blaster",
        0x5A => "fox_blaster_bullet",
        0x5B => "fox_illusion",
        // WEAPON_KIND_MARIO_FIREBALL, _WOLF_BLASTER_BULLET, _MARIOD_DRCAPSULE (the bouncing shots and Wolf's laser; traced from phase 5)
        0x15 => "mario_fireball",
        0xCA => "wolf_blaster_bullet",
        0xD7 => "mariod_drcapsule",
        // phase 6: more shots (WEAPON_KIND_*): Falco's laser and gun, Luigi's fireball, Samus's charge shot / missile / bomb and gun, Sheik's needle,
        // Pit's arrow and bow, Link's arrow / boomerang / bow, Pikachu's thunder jolt, Mega Man's buster shot, Ness's PK Fire, Lucario's aura sphere
        0x84 => "falco_blaster",
        0x85 => "falco_blaster_bullet",
        0x86 => "falco_illusion",
        0x53 => "luigi_fireball",
        0x25 => "samus_cshot",
        0x27 => "samus_missile",
        0x26 => "samus_bomb",
        0x2A => "samus_gun",
        // wave 30c (46c): Samus's grapple beam, and the Links' hookshot candidates (the kinds next to their boomerang / bow / arrow; renamed once the recording shows which is live)
        0x2D => "samus_gbeam",
        0x20 => "link_k20",
        0x21 => "link_k21",
        0x22 => "link_k22",
        0x23 => "link_k23",
        0xC4 => "toonlink_k_c4",
        0xC5 => "toonlink_k_c5",
        0xC6 => "toonlink_k_c6",
        0x1A9 => "younglink_k_1a9",
        0x1AA => "younglink_k_1aa",
        0x1AB => "younglink_k_1ab",
        0x73 => "sheik_needle",
        0x91 => "pit_bowarrow",
        0x90 => "pit_bow",
        0x1F => "link_bowarrow",
        0x1D => "link_boomerang",
        0x1E => "link_bow",
        0x4D => "pikachu_dengeki",
        // wave 19c: Thunder's bolt and cloud, Quick Attack's dummy (the Pichu sets 0xDE / 0xDF / 0xE2 minus 0x90)
        0x4E => "pikachu_kaminari",
        0x4F => "pikachu_cloud",
        0x52 => "pikachu_specialupdummy",
        0x145 => "rockman_rockbuster",
        0x60 => "ness_pk_fire",
        0x5F => "ness_pk_flash",
        // wave 20d: PK Thunder; Isabelle: the balloon, the swing, the Lloid Rocket, the Fishing Rod and its line
        0x61 => "ness_pk_thunder",
        0x1D7 => "shizue_balloon",
        0x1E4 => "shizue_swing",
        0x1E5 => "shizue_clayrocket",
        0x1E6 => "shizue_fishingrod",
        0x1E7 => "shizue_fishingline",
        0xB4 => "lucario_auraball",
        0xB5 => "lucario_qigong",
        // phase 8: Mega Man's Metal Blade (the build's WEAPON_KIND 0x8E; lua_const.rs names that value METAKNIGHT_BUNSHIN and has no Metal Blade kind)
        0x8E => "rockman_metalblade",
        // phase 8: Link's bomb (an ITEM kind)
        0x78 => "link_bomb",
        // phase 7: King Dedede's Gordo, Toon Link's boomerang, Inkling's ink shot, Samus's super missile
        0xAD => "dedede_gordo",
        0xC1 => "toonlink_boomerang",
        // phase 8: Toon Link's bow and arrow
        0xC2 => "toonlink_bow",
        0xC3 => "toonlink_bowarrow",
        0x185 => "inkling_inkbullet",
        // phase 10: Inkling's Splat Bomb, squid, Roller, its ink trail and splash
        0x186 => "inkling_splashbomb",
        0x187 => "inkling_squid",
        0x188 => "inkling_roller",
        0x189 => "inkling_rollerink",
        0x18D => "inkling_splash",
        // phase 9: Toon Link's bomb (an ITEM kind), Mewtwo's Shadow Ball, Robin's Thunder and tome
        0x7B => "toonlink_bomb",
        0x155 => "mewtwo_shadowball",
        0x11A => "reflet_thunder",
        0x118 => "reflet_book",
        0x119 => "reflet_window",
        0x11B => "reflet_elwind",
        0x11C => "reflet_gigafire",
        0x11D => "reflet_chrom",
        0x2B => "samus_supermissile",
        // phase 12 (2026-10-29): the articles that hit the dummy in the stuck-specials recordings (research/ultimate/status_interpreter.md 18b): Buddy's egg, Sephiroth's flare,
        // Pac-Man's pellet / trampoline / hydrant and bonus fruit (ITEM kinds), Pyra / Mythra's swords and shots
        0x204 => "buddy_bullet",
        0x246 => "edge_fire",
        0x247 => "edge_flash",
        0x248 => "edge_flare1",
        0x249 => "edge_flare2",
        0x24A => "edge_flaredummy",
        0x24B => "edge_background",
        0x13E => "pacman_esa",
        0x13F => "pacman_trampoline",
        0x140 => "pacman_firehydrant",
        0x141 => "pacman_firehydrant_water",
        0x142 => "pacman_bigpacman",
        0x143 => "pacman_artisticpoint",
        0x144 => "pacman_fairy",
        0x1AD => "buddy_bomb",
        0x251 => "elight_esword",
        0x252 => "elight_bunshin",
        0x253 => "elight_exprosiveshot",
        0x254 => "elight_spreadbullet",
        0x255 => "elight_meteor",
        0x256 => "elight_beam",
        0x257 => "elight_windummy",
        0x258 => "elight_winsword",
        // phase 13 (2026-10-29): the wave-2 fighters' articles (research/ultimate/status_interpreter.md 19a): Cloud's Blade Beam, Palutena's Explosive Flame / Autoreticle / Reflect Barrier,
        // Greninja's Water Shuriken (and its substitute), Ryu's Hadoken, Bayonetta's bullet, Yoshi's egg and star, Captain Falcon's, Kirby's cutter and star
        0x16C => "cloud_wave",
        0x110 => "palutena_explosiveflame",
        0x111 => "palutena_explosiveflame_reserve",
        0x112 => "palutena_autoaimbullet",
        0x113 => "palutena_autoreticle",
        0x114 => "palutena_reflectionboard",
        0x137 => "gekkouga_shuriken",
        0x138 => "gekkouga_water",
        0x13C => "gekkouga_bunshin",
        0x15B => "ryu_hadoken",
        0x15C => "ryu_shinkuhadoken",
        0x16E => "bayonetta_specialn_bullet",
        0x1E8 => "packun_spikeball",
        0x1E9 => "packun_poisonbreath",
        0x1EA => "packun_mario",
        0x1EB => "packun_bosspackun",
        0x38 => "yoshi_star",
        0x39 => "yoshi_tamago",
        0x57 => "captain_bluefalcon",
        0x58 => "captain_falconpunch",
        0x3D => "kirby_finalcuttershot",
        0x3E => "kirby_starmissile",
        // phase 14 (2026-10-30; research/ultimate/status_interpreter.md 20a): the articles of wave 3 that hit the dummy or that a status waits on: Kamui, Ridley, Dark Samus, Snake, Wario,
        // Villager, Byleth, Sonic, Lucas and Hero (WEAPON_KIND_* of lua_const.rs)
        0x174 => "kamui_ryusensya",
        0x175 => "kamui_dragonhand",
        0x176 => "kamui_spearhand",
        0x177 => "kamui_waterdragon",
        0x178 => "kamui_waterstream",
        0x1B7 => "ridley_breath",
        0x1B8 => "ridley_gunship",
        0x2E => "samusd_cshot",
        0x33 => "samusd_gun",
        0x2F => "samusd_bomb",
        0x30 => "samusd_missile",
        0x31 => "samusd_laser",
        0x32 => "samusd_laser2",
        0x34 => "samusd_supermissile",
        0x35 => "samusd_transportation",
        0x36 => "samusd_gbeam",
        0x37 => "samusd_bunshin",
        0x191 => "snake_rpg7",
        0x192 => "snake_trenchmortar",
        0x193 => "snake_trenchmortar_bullet",
        0x194 => "snake_nikita",
        0x195 => "snake_nikita_missile",
        0x196 => "snake_cypher",
        0x197 => "snake_c4",
        0x198 => "snake_c4_switch",
        0x199 => "snake_grenade",
        0x19A => "snake_flare_grenades",
        0x19B => "snake_reticle",
        0x19C => "snake_reticle_cursor",
        0x19D => "snake_lock_on_cursor",
        0x19E => "snake_lock_on_cursor_ready",
        0x19F => "snake_missile",
        0x8A => "wario_wariobike",
        0x8B => "wario_garlic",
        0x8C => "wario_warioman",
        0xF8 => "murabito_flowerpot",
        0xF9 => "murabito_umbrella",
        0xFA => "murabito_bowling_ball",
        0xFB => "murabito_firework",
        0xFC => "murabito_slingshot",
        0xFD => "murabito_bullet",
        0xFE => "murabito_weeds",
        0xFF => "murabito_butterflynet",
        0x100 => "murabito_balloon",
        0x101 => "murabito_clayrocket",
        0x102 => "murabito_seed",
        0x103 => "murabito_sprout",
        0x104 => "murabito_tree",
        0x105 => "murabito_stump",
        0x106 => "murabito_sprinkling_water",
        0x107 => "murabito_helmet",
        0x108 => "murabito_tomnook",
        0x109 => "murabito_tommy",
        0x10A => "murabito_timmy",
        0x10B => "murabito_house",
        0x10C => "murabito_furniture",
        0x10D => "murabito_moneybag",
        0x10E => "murabito_beetle",
        0x20C => "master_axe",
        0x20D => "master_bow",
        0x20E => "master_arrow1",
        0x20F => "master_arrow2",
        0x210 => "master_spear",
        0x211 => "master_sword",
        0x212 => "master_baton",
        0x213 => "master_background",
        0x214 => "master_sword2",
        0x215 => "master_swordflare",
        0xD1 => "sonic_homingtarget",
        0xD2 => "sonic_gimmickjump",
        0xD3 => "sonic_supersonic",
        0xD4 => "sonic_chaosemerald",
        0x161 => "lucas_pk_freeze",
        0x162 => "lucas_pk_fire",
        0x163 => "lucas_pk_thunder",
        0x164 => "lucas_pk_starstorm",
        0x165 => "lucas_himohebi",
        0x166 => "lucas_himohebi2",
        0x167 => "lucas_doseitable",
        0x168 => "lucas_needle",
        0x169 => "lucas_kumatora",
        0x16A => "lucas_bonnie",
        0x1F5 => "brave_fireball",
        0x1F6 => "brave_spark",
        0x1F7 => "brave_lightning",
        0x1F8 => "brave_tornado",
        0x1F9 => "brave_explosion",
        0x1FA => "brave_flash",
        0x1FB => "brave_deathball",
        0x1FC => "brave_crash",
        0x1FD => "brave_sleep",
        0x1FE => "brave_blue",
        // phase 14 (2026-10-30, research/ultimate/status_interpreter.md 20c): Pyra's sword / fire pillars / blaze pillar and wind swords, the Ice Climbers' ice and wind articles
        // (Ice Shot, Blizzard, Belay's condor and rubber, the iceberg), Shulk's Monado vision allies, Dolly's waves, Min Min's arms and rings, Sora's spell articles
        0x24C => "eflame_esword",
        0x24D => "eflame_firepillar",
        0x24E => "eflame_blazepillar",
        0x24F => "eflame_windummy",
        0x250 => "eflame_winsword",
        0x179 => "popo_condor",
        0x17A => "popo_blizzard",
        0x17B => "popo_rubber",
        0x17C => "popo_iceshot",
        0x17D => "popo_iceberg",
        0x17E => "popo_iceberg_wind",
        0x17F => "popo_iceberg_hit",
        0x180 => "popo_whitebear",
        0x134 => "shulk_dunban",
        0x135 => "shulk_riki",
        0x136 => "shulk_fiora",
        0x208 => "dolly_wave",
        0x209 => "dolly_burst",
        0x20A => "dolly_cap",
        0x20B => "dolly_fire",
        0x216 => "tantan_spiralleft",
        0x217 => "tantan_spiralright",
        0x218 => "tantan_punch1",
        0x219 => "tantan_punch2",
        0x21A => "tantan_punch3",
        0x21B => "tantan_ring",
        0x21C => "tantan_beam",
        0x21D => "tantan_ally1",
        0x21E => "tantan_ally2",
        0x21F => "tantan_ally3",
        0x220 => "tantan_ally4",
        0x221 => "tantan_ally5",
        0x222 => "tantan_ally6",
        0x22B => "tantan_spiralsimple",
        0x25E => "trail_lockoncursor",
        0x25F => "trail_fire",
        0x260 => "trail_cloud",
        0x261 => "trail_thunder",
        0x262 => "trail_ice",
        0x263 => "trail_beam",
        0x264 => "trail_hole",
        0x265 => "trail_box",
        0x266 => "trail_flower",
        // phase 15 (2026-10-30, research/ultimate/status_interpreter.md 22a): the shots of the wave-5 roster that hit the dummy: Ken's Hadoken / Shinryuken, Diddy's popgun (a held prop) and barrel jet,
        // Duck Hunt's clay and can, Koopa Jr.'s cannonball / hammer, K. Rool's cannonball and spit, Richter's and Simon's axe / cross, Young Link's boomerang / bow / arrow, R.O.B.'s beam / gyro, Wii Fit's sun bullet, Pichu's jolt
        0x15E => "ken_hadoken",
        0x15F => "ken_shinkuhadoken",
        0x160 => "ken_shinryuken",
        0xA2 => "diddy_gun",
        0xA3 => "diddy_barreljet",
        0xA4 => "diddy_peanuts",
        0x11E => "duckhunt_gunman",   // wave 33e: the Wild Gunman (down special) and its neighbour, to see which is which in the trace
        0x11F => "duckhunt_gunman_unk",
        0x120 => "duckhunt_clay",
        0x121 => "duckhunt_can",
        0x12C => "koopajr_hammer",
        0x12D => "koopajr_picopicohammer",
        0x12E => "koopajr_magichand",
        0x12F => "koopajr_cannonball",
        // wave 24e: Bowser Jr.'s Clown Kart (side special), the clown car Abandon Ship leaves behind, the batten, and K. Rool's pack, crown (the Crownerang), hat and blunderbuss
        0x130 => "koopajr_kart",
        0x131 => "koopajr_remainclown",
        0x132 => "koopajr_shadowmario",
        0x133 => "koopajr_batten",
        0x1A0 => "krool_backpack",
        0x1A1 => "krool_crown",
        0x1A2 => "krool_piratehat",
        0x1A3 => "krool_blunderbuss",
        0x1A4 => "krool_ironball",
        0x1A5 => "krool_spitball",
        0x1AE => "simon_axe",
        0x1AF => "simon_cross",
        0x1BF => "richter_axe",
        0x1C0 => "richter_cross",
        0x1A6 => "younglink_boomerang",
        0x1A7 => "younglink_bow",
        0x1A8 => "younglink_bowarrow",
        0xB7 => "robot_gyro",
        0xB8 => "robot_gyroholder",   // wave 33e
        0xB9 => "robot_beam",
        0xED => "wiifit_sunbullet",
        // wave 9 (2026-10-30): Giga Bowser's Fire Breath, Bowser's breath, Ivysaur's seed / leaf / vine, Charizard's breath / explosion / daimonji, Squirtle's water, Yoshi's helper objects
        0x6D => "koopa_breath",
        0x6E => "koopa_koopag",
        0x1B9 => "koopag_breath",
        0x182 => "pfushigisou_seed",
        0x183 => "pfushigisou_leafcutter",
        0x184 => "pfushigisou_vine",
        0xCE => "plizardon_breath",
        0xCF => "plizardon_explosion",
        0xD0 => "plizardon_daimonji",
        0x181 => "pzenigame_water",
        0x3A => "yoshi_yoshimob",
        0x3B => "yoshi_yoshibg01",
        0xDC => "pichu_dengekidama",
        0xDD => "pichu_dengeki",
        // wave 14e (30e): the articles the ground specials of ~60 fighters make or hold (research/ultimate/status_interpreter.md 30e); the ones without a hit are presentation-only (cosmetic())
        0x17 => "mario_pump",
        0x18 => "mario_pump_water",   // wave 27b (43b): F.L.U.D.D.'s water, the hit that pushes (not cosmetic)
        0x1a => "mario_dokan",
        0x1c => "donkey_dkbarrel",
        0x24 => "link_parasail",
        0x3c => "kirby_hammer",
        0x3f => "kirby_hat",
        0x2c => "samus_transportation",
        0x5c => "fox_arwing",
        0x51 => "pikachu_monsterball",
        0x42 => "kirby_warpstar",
        0x47 => "kirby_stone",
        0x54 => "luigi_dokan",
        0x67 => "peach_kassar",
        0x68 => "peach_kinopio",
        0x69 => "peach_kinopiospore",   // wave 31a: Toad's spores
        0x6a => "daisy_kassar",
        0x6b => "daisy_kinopio",
        0x6c => "daisy_kinopiospore",
        0x6f => "zelda_dein",
        0x70 => "zelda_dein_s",
        0x71 => "zelda_phantom",
        0x74 => "sheik_needlehave",
        0x75 => "sheik_fusin",
        0x77 => "gamewatch_food",
        0x79 => "gamewatch_parachute",
        0x7f => "gamewatch_entry",
        0x8d => "metaknight_mantle",
        0x95 => "szerosuit_paralyzer_bullet",
        0x96 => "szerosuit_whip",
        0x99 => "szerosuit_gunship",
        0x9c => "szerosuit_whip2",
        0x9d => "pikmin_pikmin",
        0x9e => "pikmin_dolfin",
        0xb3 => "ike_sword",
        0xd6 => "purin_monsterball",
        0xde => "pichu_kaminari",
        0xdf => "pichu_cloud",
        0xe1 => "pichu_monsterball",
        0xe2 => "pichu_specialupdummy",
        0xe3 => "lucina_mask",
        0xe4 => "pitb_bow",
        0xe5 => "pitb_bowarrow",
        0xe6 => "rosetta_tico",
        0xe7 => "rosetta_starpiece",
        0xe9 => "rosetta_pointer",
        0xec => "wiifit_hulahoop",
        0xee => "wiifit_balanceboard",
        0xef => "wiifit_wiibo",
        0xf4 => "littlemac_sweatlittlemac",
        0xf5 => "littlemac_throwsweat",
        0x146 => "rockman_crashbomb",
        0x147 => "rockman_rushcoil",
        0x148 => "rockman_leafshield",
        0x153 => "rockman_rightarm",
        0x156 => "mewtwo_bindball",
        0x16b => "roy_sword",
        0x1b6 => "chrom_sword",
        0x1ba => "gaogaen_rope",   // wave 36b: Alolan Whip's rope (WEAPON, GENERATE_ARTICLE_ROPE)
        0x1bc => "gaogaen_monsterball",
        0x1cf => "element_changer",
        0x1d0 => "element_diver",
        0x1ec => "jack_doyle",
        0x1ed => "jack_fire",
        0x1ee => "jack_fire2",
        0x1ef => "jack_k1ef",
        0x1f0 => "jack_k1f0",
        0x1f1 => "jack_wirerope",
        0x1f2 => "jack_k1f2",
        0x1f3 => "jack_k1f3",
        0x230 => "pickel_crack",
        0x22f => "pickel_wing",   // the elytra
        0x233 => "pickel_stone",   // the pressure plate
        0x238 => "pickel_forge",   // wave 32a: the anvil, the down tilt's fire and the down smash's lava
        0x241 => "pickel_melt",
        0x243 => "pickel_fire",
        0x231 => "pickel_trolley",
        0x232 => "pickel_rail",
        0x235 => "pickel_table",
        0x23c => "pickel_pick",
        0x23d => "pickel_shovel",
        0x23f => "pickel_entryobject",
        0x259 => "demon_blaster",
        // R6-U-ARTS: weapons the sim made no article for until wave PT1219 round 6, listed as cosmetic (ids from 1000, which tracediff drops) so the
        // older traces keep their ordinals; their places are read off the raw trace
        0x154 => "rockman_airshooter",
        0x14a => "rockman_hardknuckle",
        0x1d6 => "shizue_bullet",
        0x1d1 => "shizue_pot",
        0x7e => "gamewatch_breath",
        0x1ff => "buddy_pad",
        _ => return None,
    })
}

/// Presentation-only weapon kinds (their ids count from 1000): the blaster gun Fox holds.
fn cosmetic(oid: u32, kind: i32) -> bool {
    oid >> 28 != 4 && (kind == 0x59 || kind == 0x84 || kind == 0x2A || kind == 0x90 || kind == 0x1E || kind == 0xC2 || kind == 0x118 || kind == 0xA2 || kind == 0x1A7
        // held props of Villager (umbrella, slingshot, net) and Byleth (axe, bow, spear, sword, baton, sword2, flare, background)
        || matches!(kind, 0x17 | 0x1a | 0x1c | 0x24 | 0x2c | 0x3c | 0x3f | 0x51 | 0x5c | 0x42 | 0x47 | 0x54 | 0x67 | 0x68 | 0x6a | 0x6b | 0x74 | 0x77 | 0x79 | 0x7f | 0x8d | 0x96 | 0x99 | 0x9c | 0x9d | 0x9e | 0xb3 | 0xd6 | 0xde | 0xdf | 0xe1 | 0xe2 | 0xe3 | 0xe4 | 0xe6 | 0xe9 | 0xec | 0xee | 0xef | 0xf4 | 0x153 | 0x16b | 0x1b6 | 0x1bc | 0x1cf | 0x1d0 | 0x230 | 0x232 | 0x235 | 0x23c | 0x23d | 0x23f)
        || matches!(kind, 0x33 | 0xF9 | 0xFC | 0xFF | 0x20C | 0x20D | 0x210 | 0x211 | 0x212 | 0x213 | 0x214 | 0x215)
        // R6-U-ARTS (above): Air Shooter, Hard Knuckle, Isabelle's pellet and pot, Game & Watch's breath, Banjo's pad (Woosh's tornado and Inkling's splash were listed already)
        || matches!(kind, 0x154 | 0x14a | 0x1d6 | 0x1d1 | 0x7e | 0x1ff))
}

/// The weapons in play last tick (battle object id, item id), and the next ordinals. A battle object
/// id absent last tick is a new weapon (the game reuses ids). Cleared per script.
struct Order {
    live: Vec<(u32, u32)>,
    next: u32,
    next_cosmetic: u32,
}
static ORDER: Mutex<Order> = Mutex::new(Order { live: Vec::new(), next: 0, next_cosmetic: 1000 });

pub fn reset() {
    let mut x = EXTRA.lock().unwrap();
    x.seen.clear();
    x.live.clear();
    x.unnamed.clear();
    drop(x);
    let mut o = ORDER.lock().unwrap();
    o.live.clear();
    o.next = 0;
    o.next_cosmetic = 1000;
}

/// Weapon battle object ids are 0x10000000 | index << 16 | low: the first weapon of a match (P1 Fox's
/// blaster gun) is 0x10000000, his first bullet 0x10010000; P2's gun was 0x10210000 (the index looks
/// partitioned per fighter, 0x20 each; the low half stayed 0 in every trace). A shot bullet is released
/// from its fighter's ArticleModule (get_active_num counts it, get_article_from_no no longer returns
/// it), so the probe checks every index with `is_active` each tick. Ids a fighter's ArticleModule holds
/// (a held weapon) are also followed while active, so a weapon outside that pattern is still listed,
/// and each is logged once to debug.log.
const WEAPON_ID0: u32 = 0x1000_0000;
const WEAPON_INDICES: u32 = 0x100;

struct Extra {
    /// ids read from ArticleModules (logged once)
    seen: Vec<u32>,
    /// the ones outside the scanned pattern, followed while active
    live: Vec<u32>,
    /// weapon kinds found active but not named (logged once)
    unnamed: Vec<i32>,
}
static EXTRA: Mutex<Extra> = Mutex::new(Extra { seen: Vec::new(), live: Vec::new(), unnamed: Vec::new() });

pub unsafe fn weapons(fs: &[(usize, Boma)]) -> Vec<Weapon> {
    let mut v: Vec<Weapon> = Vec::new();
    let mut ids: Vec<u32> = Vec::new();
    for i in 0..WEAPON_INDICES {
        let id = WEAPON_ID0 | i << 16;
        if app::sv_battle_object::is_active(id) {
            ids.push(id);
        }
    }
    // ITEM-category objects (0x40000000 | index << 16; items are off in the scenarios, so what is active here is what a fighter made: Pac-Man's Bonus Fruit)
    for i in 0..0x40u32 {
        let id = 0x4000_0000 | i << 16;
        if app::sv_battle_object::is_active(id) {
            ids.push(id);
        }
    }
    {
        let mut x = EXTRA.lock().unwrap();
        for &(fp, fb) in fs {
            for &art in article_ids(&crate::trace::kind_name_pub(fb)) {
                let a = ArticleModule::get_article(fb, art);
                if a.is_null() {
                    continue;
                }
                let id = smash::app::lua_bind::Article::get_battle_object_id(a) as u32;
                if !x.seen.contains(&id) {
                    x.seen.push(id);
                    crate::util::dbg(&format!("article port {} id {} -> battle object {:#x}", fp, art, id));
                }
                let scanned = id & 0xF000_FFFF == WEAPON_ID0 && (id >> 16) & 0xFFF < WEAPON_INDICES;
                if !scanned && !x.live.contains(&id) {
                    x.live.push(id);
                }
            }
        }
        // an item in a fighter's hand (Pac-Man's Bonus Fruit is picked up with ItemModule::pickup_item, not an article): followed from the hand, and on after it is thrown
        for &(fp, fb) in fs {
            for slot in 0..3 {
                if !ItemModule::is_have_item(fb, slot) {
                    continue;
                }
                let id = ItemModule::get_have_item_id(fb, slot) as u32;
                if id == 0 {
                    continue;
                }
                if !x.seen.contains(&id) {
                    x.seen.push(id);
                    crate::util::dbg(&format!("held item port {} slot {} -> battle object {:#x}", fp, slot, id));
                }
                let scanned = id & 0xF000_FFFF == WEAPON_ID0 && (id >> 16) & 0xFFF < WEAPON_INDICES;
                if !scanned && !x.live.contains(&id) {
                    x.live.push(id);
                }
            }
        }
        x.live.retain(|&id| app::sv_battle_object::is_active(id));
        for &id in x.live.iter() {
            if !ids.contains(&id) {
                ids.push(id);
            }
        }
    }
    for id in ids {
        let wb = app::sv_battle_object::module_accessor(id);
        if wb.is_null() || (*wb).battle_object_id != id {
            continue;
        }
        let k = app::utility::get_kind(&mut *wb);
        if object_kind_name(id, k).is_none() {
            let mut x = EXTRA.lock().unwrap();
            if !x.unnamed.contains(&k) {
                x.unnamed.push(k);
                crate::util::dbg(&format!("weapon kind {:#x} (battle object {:#x}) has no name in weapon_kind_name", k, id));
            }
            continue;
        }
        // the fighter that made it (ACTIVATE_FOUNDER_ID; a reflect keeps it) and the one its hits score
        // for now: the fighter of its team (TeamModule::team_no; a reflect gives it the reflector's)
        let founder = WorkModule::get_int(wb, *WEAPON_INSTANCE_WORK_ID_INT_ACTIVATE_FOUNDER_ID) as u32;
        let spawner = fs.iter().find(|f| (*f.1).battle_object_id == founder).map_or(usize::MAX, |f| f.0);
        let team = TeamModule::team_no(wb) as i64;
        let owner = fs.iter().find(|f| TeamModule::team_no(f.1) as i64 == team).map_or(spawner, |f| f.0);
        v.push(Weapon { id: 0, oid: id, boma: wb, spawner, owner });
    }
    let mut o = ORDER.lock().unwrap();
    // new ones in battle object id order
    v.sort_by_key(|w| w.oid);
    let mut live = Vec::new();
    for w in v.iter_mut() {
        w.id = match o.live.iter().find(|x| x.0 == w.oid) {
            Some(x) => x.1,
            None => {
                let k = app::utility::get_kind(&mut *w.boma);
                if cosmetic(w.oid, k) {
                    o.next_cosmetic += 1;
                    o.next_cosmetic - 1
                } else {
                    o.next += 1;
                    o.next - 1
                }
            }
        };
        live.push((w.oid, w.id));
    }
    o.live = live;
    // listed in spawn order
    v.sort_by_key(|w| w.id);
    v
}

/// The `items` list (TRACE.md §2.2), "" when no weapon is in play.
pub unsafe fn items_json(ws: &[Weapon], fs: &[(usize, Boma)]) -> String {
    if ws.is_empty() {
        return String::new();
    }
    let mut s = String::from(", \"items\": [");
    for (i, w) in ws.iter().enumerate() {
        let b = w.boma;
        if i > 0 {
            s.push_str(", ");
        }
        let k = app::utility::get_kind(&mut *b);
        let pos = PostureModule::pos(b);
        let _ = write!(s, "{{\"id\": {}, \"kind\": {}", w.id, k);
        if let Some(n) = object_kind_name(w.oid, k) {
            let _ = write!(s, ", \"kind_name\": \"{}\"", n);
        }
        let _ = write!(
            s,
            ", \"owner\": {}, \"state\": {}, \"anim_frame\": {}, \"pos\": [{}, {}, {}], \"vel\": [{}, {}, 0.0], \"facing\": {}, \
             \"ground\": {}, \"lifetime\": {}, \"hitlag\": {}, \"hitboxes\": [{}]",
            w.owner,
            StatusModule::status_kind(b),
            jf(MotionModule::frame(b)),
            jf((*pos).x),
            jf((*pos).y),
            jf((*pos).z),
            jf(KineticModule::get_sum_speed_x(b, *KINETIC_ENERGY_RESERVE_ATTRIBUTE_MAIN)),
            jf(KineticModule::get_sum_speed_y(b, *KINETIC_ENERGY_RESERVE_ATTRIBUTE_MAIN)),
            jf(PostureModule::lr(b)),
            StatusModule::situation_kind(b) == *SITUATION_KIND_GROUND,
            WorkModule::get_int(b, *WEAPON_INSTANCE_WORK_ID_INT_LIFE),
            crate::hits::weapon_hitlag(b),
            crate::hits::hitbox_list(b, fs)
        );
        let _ = write!(
            s,
            ", \"x\": {{\"ultimate\": {{\"object_id\": {}, \"spawner\": {}, \"motion\": \"{:#x}\", \"init_life\": {}, \"founder\": {}, \"link_owner\": {}, \
             \"attack_serial\": {}, \"team\": {}, \"hit_team\": {}, \"visible\": {}, \"kinetic_type\": {}, \"situation\": {}, \
             \"power_mul\": {}, \"atk_raw\": {}}}}}}}",
            w.oid,
            w.spawner,
            MotionModule::motion_kind(b),
            WorkModule::get_int(b, *WEAPON_INSTANCE_WORK_ID_INT_INIT_LIFE),
            WorkModule::get_int(b, *WEAPON_INSTANCE_WORK_ID_INT_ACTIVATE_FOUNDER_ID) as u32,
            WorkModule::get_int(b, *WEAPON_INSTANCE_WORK_ID_INT_LINK_OWNER) as u32,
            WorkModule::get_int(b, *WEAPON_INSTANCE_WORK_ID_INT_ATTACK_SERIAL_ID),
            TeamModule::team_no(b) as i64,
            TeamModule::hit_team_no(b) as i64,
            VisibilityModule::is_visible(b),
            KineticModule::get_kinetic_type(b),
            StatusModule::situation_kind(b),
            jf(crate::hits::power_mul(b)),
            crate::hits::atk_raw(b)
        );
        if object_kind_name(w.oid, k) == Some("pikmin_pikmin") {
            // a Pikmin's HP (WEAPON_PIKMIN_PIKMIN_INSTANCE_WORK_ID_INT_HP), its clatter time (SPECIAL_S_CLING's
            // shake-off count) and its hurtboxes (PT1219: what a clinging Pikmin can be hit by)
            s.truncate(s.len() - 3);
            let _ = write!(
                s,
                ", \"hp\": {}, \"clatter\": {}, \"hurtboxes\": [{}]}}}}}}",
                WorkModule::get_int(b, *WEAPON_PIKMIN_PIKMIN_INSTANCE_WORK_ID_INT_HP),
                jf(ControlModule::get_clatter_time(b, 0)),
                crate::hits::hurtbox_list(b)
            );
        }
    }
    s.push(']');
    s
}

/// ReflectorModule (module accessor +0x108; the ShieldModule class): Fox's reflector is id
/// FIGHTER_FOX_REFLECTOR_KIND_REFLECTOR (0) in group FIGHTER_REFLECTOR_GROUP_EXTEND (3).
const REFLECTOR_GROUPS: [i32; 1] = [3];

/// The fighter's `reflect` field while a reflector is up: its centre (x.ultimate.pos) and, as for the
/// shield, the world radius from the shape's box (NOTES.md "Weapons").
pub unsafe fn reflect_json(b: Boma) -> String {
    for &g in REFLECTOR_GROUPS.iter() {
        if !ReflectorModule::is_shield(b, 0, g) {
            continue;
        }
        let c: [f32; 4] = std::mem::transmute(reflector_center(b, 0, g));
        let r = crate::hits::reflector_radius(b, [c[0], c[1], c[2]]);
        return format!(
            ", \"reflect\": {{\"active\": true, \"size\": {}, \"x\": {{\"ultimate\": {{\"pos\": [{}, {}, {}], \"group\": {}, \
             \"attack_mul\": {}, \"speed_mul\": {}, \"life_mul\": {}, \"limit\": {}}}}}}}",
            jf(r),
            jf(c[0]),
            jf(c[1]),
            jf(c[2]),
            g,
            jf(reflector_attack_mul(b, g)),
            jf(reflector_speed_mul(b, g)),
            jf(reflector_life_mul(b, g)),
            jf(ReflectorModule::get_attack_limit(b, g))
        );
    }
    String::new()
}
