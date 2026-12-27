// ult_article_props_defs.inc — the props the fighters' scripts ask for (PB-U-PROPS, research/ultimate/claims.toml ult.props.*). Included by ult_article.c before weapon_def.
//
// A prop is an article the scripts make with ArticleModule::generate_article and that carries no attack of its own in the sim: a model of the fighter's folder
// (fighter/<owner>/model/<article>) the game puts at the fighter (FOLLOW: the Parasol plays the owner's motion at the owner's place) or on one of the owner's joints
// (HAND: Diddy Kong's Peanut Popgun). The probe lists them as cosmetic items (ids from 1000, which tracediff drops), so a prop takes an id from its own counter
// (UltWorld.cosm_spawned) and leaves the weapons' ordinal alone. Kinds are the game's WEAPON_KIND_* with the 0x20000 bit (the probe's item kinds share one list with the items',
// claim ult.article.kind-collision); the trace writes kind & 0xFFFF. The article id is the lua constant FIGHTER_<OWNER>_GENERATE_ARTICLE_<NAME> (<NAME> the agent's part after
// the owner's name), found at the first generate.
#pragma once

#define PRP_BIT 0x20000
#define PRP_ID0 1000000u   // (item ids of the props: far above the probe's ordinals, which tracediff drops, so that --drop-item-kind's renumbering cannot bring them below 1000)
// PRP_PATH: the origin `anchor` + (forward, up) of the weapon's own joint `joint` of its clip up to frame off[2], then the owner's joint of that name (Ike's thrown sword).
// PRP_TETHER: the air tether's rope (family C): on a hand joint until the hook is thrown, then where it stood. PRP_TARGET: the Homing Attack's target marker, at the opponent.
// PRP_ROOT (family B): the place of PRP_FOLLOW, the motion and frame of its own.
enum { PRP_FOLLOW = 1, PRP_HAND = 2, PRP_PATH = 3, PRP_TETHER = 4, PRP_TARGET = 5, PRP_ROOT = 6 };
#define PRP_NOMOTION 0x7fb997a80ull   // (the probe's motion of an article that plays none)
// PRP_F_ENDLINK: the joint holds the prop only once its motion has played to the last frame (the tick after it): until then the item is at the owner's Trans joint, and
// the frame stays on the last one (Pit's bow, claim ult.props.held-bows)
// PRP_F_LATE: its status 0 (the agent's lua: which motion it plays reads the owner's motion kind) is entered in the collide phase of the tick it is made, once the owner's motion
// has changed (the owner's script makes it before its own motion switch: Villager's slingshot, sp_murabito_smash 787)
// PRP_F_OWNMOTION: it plays the owner's motion by name where its list has it, at the owner's frame (the net's catch motions)
// PRP_F_SAMESTATUS: it goes when the owner leaves the status it was made in (the status's end removes it: Villager's slingshot and umbrella)
// PRP_F_SHOOT: ArticleModule::shoot lets it go (its status 1, its place its own from then on: Wii Fit's Super Hoop)
// PRP_F_OWNRATE: until it is let go its motion steps at the owner's rate and loops over its own length (the hoop in the Up special: rate 1.3, 1.6)
// PRP_F_SITUATION: it takes the owner's situation (ground or air) at its make: its lua picks the motion by it (the hoop's wait / wait_air)
// PRP_F_OWNERVIS: hidden while the owner's whole model is hidden (Sheik's needles in her Vanish)
enum { PRP_F_ENDLINK = 1, PRP_F_LATE = 2, PRP_F_OWNMOTION = 4, PRP_F_SAMESTATUS = 8, PRP_F_SHOOT = 16, PRP_F_OWNRATE = 32, PRP_F_SITUATION = 64, PRP_F_OWNERVIS = 128 };

typedef struct PrpRow {
    u8 mode;                  // PRP_*
    const char *joint;        // PRP_HAND: the owner's joint the article's own Have joint rests on
    f32 off[3];               // PRP_HAND: the article's place in that joint's frame
    s16 link[3][2];           // the owner's status the prop takes another status of its own with: { owner status, prop status }, owner status 0 ends the list (the game's C++ does it)
    const char *anchor;       // PRP_PATH: the owner's joint whose place at the generate is the clip's origin (Ike's "sword")
    u64 vis_set, vis_shown;   // the prop shows while the owner's body set (VisibilityModule::set_int64) has this option (Roy's and Chrom's swords: the entrance's expression script); 0: the scripts' ArticleModule::set_visibility_whole
    u8 flags;                 // PRP_F_* (PB-U-PROPS-B)
    u32 wflag;                // the article's own work flag its lua reads (0: none), raised for the first status when the owner's motion is wflag_motion (the slingshot's front shot)
    const char *wflag_motion;
    f32 fly[6];               // PRP_F_SHOOT: the let-go flight: the first speed up, its fall per tick, the fall speed limit, the ticks of status 1 (then status 2), what an air make takes off the first speed and adds to the limit, the ticks of status 2 (its break, then it is gone)
    const char *st_motion[3]; // the motion a status plays that its lua names none for (status 2 of the hoop: its break)
    const char *map_from, *map_to;   // the owner's motion (hash name) at its make -> the article's motion it starts with (where its own lua names none: the umbrella)
    u8 ord;                   // the prop is one the probe numbers with the weapons (an id from the ordinal: items_spawned), not a cosmetic item
    s16 tfr;                  // PRP_TETHER: the rope clip's frame while it hangs (the rope's length in clip frames: fitted per rope, claim ult.props.tether-rope)
    u8 nreach;                // PRP_TETHER: the ticks the rope spends in its REACH status (7) after the owner's tether begins, riding the hand
    s16 rf[2];                // PRP_TETHER: the clip's frames of those ticks
    u8 hide0;                 // PRP_TETHER: the rope is hidden (motion "invalid") until its REACH (Ivysaur's vine)
    u64 mot;                  // PRP_TARGET: the prop's one motion (hash read off the recording)
    s16 hand_st;              // PRP_HAND: the joint rules only while the owner is in this status, else the prop stands at the owner's place (0: always the joint)
} PrpRow;

static UltWeaponDef kWeaponsPRP[] = {
    // Peach's and Daisy's Parasol (claim ult.props.kassar): made by SPECIAL_HI's game script, plays the owner's motions at the owner's place
    { ULT_WK_PEACH_KASSAR, "peach", -1, "peach_kassar", "peach_kassar", 0, NULL, 0.0F },
    { ULT_WK_DAISY_KASSAR, "daisy", -1, "daisy_kassar", "daisy_kassar", 0, NULL, 0.0F },
    // Diddy Kong's Peanut Popgun (claim ult.props.diddy-gun): in his hand through the charge
    { ULT_WK_DIDDY_GUN, "diddy", -1, "diddy_gun", "diddy_gun", 0, NULL, 0.0F },
    // PB-U-PROPS-A: the swords, the mantle, the mask, the board and the Wii-bo, the sweat (follow the owner's motion; claim ult.props.follow-a)
    { ULT_WK_IKE_SWORD, "ike", -1, "ike_sword", "ike_sword", 0, NULL, 0.0F },
    { ULT_WK_ROY_SWORD, "roy", -1, "roy_sword", "roy_sword", 0, NULL, 0.0F },
    { ULT_WK_CHROM_SWORD, "chrom", -1, "chrom_sword", "chrom_sword", 0, NULL, 0.0F },
    { ULT_WK_METAKNIGHT_MANTLE, "metaknight", -1, "metaknight_mantle", "metaknight_mantle", 0, NULL, 0.0F },
    { ULT_WK_LUCINA_MASK, "lucina", -1, "lucina_mask", "lucina_mask", 0, NULL, 0.0F },
    { ULT_WK_WIIFIT_BALANCEBOARD, "wiifit", -1, "wiifit_balanceboard", "wiifit_balanceboard", 0, NULL, 0.0F },
    { ULT_WK_WIIFIT_WIIBO, "wiifit", -1, "wiifit_wiibo", "wiifit_wiibo", 0, NULL, 0.0F },
    { ULT_WK_LITTLEMAC_SWEAT, "littlemac", -1, "littlemac_sweatlittlemac", "littlemac_sweatlittlemac", 0, NULL, 0.0F },
    { ULT_WK_LITTLEMAC_THROWSWEAT, "littlemac", -1, "littlemac_throwsweat", "littlemac_throwsweat", 0, NULL, 0.0F },
    // --- family C: free props with their own statuses (PB-U-PROPS-C) ---
    // the air tethers' ropes (claim ult.props.tether-rope): made by the special's game script, in the probe's weapon ordinal
    { ULT_WK_JACK_WIREROPE, "jack", -1, "jack_wirerope", "jack_wirerope", 0, NULL, 0.0F },
    { ULT_WK_LUCAS_HIMOHEBI2, "lucas", -1, "lucas_himohebi2", "lucas_himohebi2", 0, NULL, 0.0F },
    { ULT_WK_PFUSHIGISOU_VINE, "pfushigisou", -1, "pfushigisou_vine", "pfushigisou_vine", 0, NULL, 0.0F },
    { ULT_WK_SHIZUE_FISHINGLINE, "shizue", -1, "shizue_fishingline", "shizue_fishingline", 0, NULL, 0.0F },
    // Simon's and Richter's whip wire (claim ult.tether.whip-air): the whip aerial's tether, made by ATTACK_AIR's main; a logic article (no model of its own: the whip draws)
    { ULT_WK_SIMON_WHIPWIRE, "simon", -1, "simon_whipwire", "simon_whipwire", 0, NULL, 0.0F },
    { ULT_WK_RICHTER_WHIPWIRE, "richter", -1, "richter_whipwire", "richter_whipwire", 0, NULL, 0.0F },
    // the grab articles (claim ult.props.grab-articles): made by the grabs' and the air lasso's game scripts, numbered with the weapons; drawn by the presentation's own
    // rules (models.c ult_draw_gbeam for the beam; the hookshot's chain is not drawn)
    { ULT_WK_SAMUS_GBEAM, "samus", -1, "samus_gbeam", "samus_gbeam", 0, NULL, 0.0F },
    { ULT_WK_SAMUSD_GBEAM, "samusd", -1, "samusd_gbeam", "samusd_gbeam", 0, NULL, 0.0F },
    { ULT_WK_TOONLINK_HOOKSHOT, "toonlink", -1, "toonlink_hookshot", "toonlink_hookshot", 0, NULL, 0.0F },
    { ULT_WK_TOONLINK_HOOKSHOT_HAND, "toonlink", -1, "toonlink_hookshot_hand", "toonlink_hookshot_hand", 0, NULL, 0.0F },
    { ULT_WK_YOUNGLINK_HOOKSHOT, "younglink", -1, "younglink_hookshot", "younglink_hookshot", 0, NULL, 0.0F },
    { ULT_WK_YOUNGLINK_HOOKSHOT_HAND, "younglink", -1, "younglink_hookshot_hand", "younglink_hookshot_hand", 0, NULL, 0.0F },
    // Lucas's Rope Snake (claim ult.props.himohebi): the hook of his tether and the rope of his grab
    { ULT_WK_LUCAS_HIMOHEBI, "lucas", -1, "lucas_himohebi", "lucas_himohebi", 0, NULL, 0.0F },
    // Sonic's Homing Attack target (claim ult.props.homing-target): the marker the START status's native search makes on the opponent
    { ULT_WK_SONIC_HOMINGTARGET, "sonic", -1, "sonic_homingtarget", "sonic_homingtarget", 0, NULL, 0.0F },
    // Family B (PB-U-PROPS-B, claims ult.props.held-*, ult.props.hulahoop): held on the owner
    { ULT_WK_PIT_BOW, "pit", -1, "pit_bow", "pit_bow", 0, NULL, 0.0F },
    { ULT_WK_PITB_BOW, "pitb", -1, "pitb_bow", "pitb_bow", 0, NULL, 0.0F },
    { ULT_WK_SHEIK_NEEDLEHAVE, "sheik", -1, "sheik_needlehave", "sheik_needlehave", 0, NULL, 0.0F },
    { ULT_WK_MURABITO_SLINGSHOT, "murabito", -1, "murabito_slingshot", "murabito_slingshot", 0, NULL, 0.0F },
    { ULT_WK_MURABITO_UMBRELLA, "murabito", -1, "murabito_umbrella", "murabito_umbrella", 0, NULL, 0.0F },
    { ULT_WK_MURABITO_BUTTERFLYNET, "murabito", -1, "murabito_butterflynet", "murabito_butterflynet", 0, NULL, 0.0F },
    { ULT_WK_WIIFIT_HULAHOOP, "wiifit", -1, "wiifit_hulahoop", "wiifit_hulahoop", 0, NULL, 0.0F },
    // K. Rool's Propellerpack (PB-U-KROOL, claim ult.krool.backpack): made by his up special's status, its statuses his (change_status_exist), its place his
    { ULT_WK_KROOL_BACKPACK, "krool", -1, "krool_backpack", "krool_backpack", 0, NULL, 0.0F },    // Isabelle's slingshot (wave PT1219 round 6): Villager's, held the same way (her lua has no FLAG_FRONT: the forward air's flag is his)
    { ULT_WK_SHIZUE_SLINGSHOT, "shizue", -1, "shizue_slingshot", "shizue_slingshot", 0, NULL, 0.0F },
};
// (every row names its fields: the families each add fields, and positional rows drifted once)
static const PrpRow kPrp[SM_ARRAY_COUNT(kWeaponsPRP)] = {
    { .mode = PRP_FOLLOW },   // peach_kassar
    { .mode = PRP_FOLLOW, .anchor = "haver" },   // daisy_kassar (her entrance: on her HaveR)
    { .mode = PRP_HAND, .joint = "havel", .off = { 0.0F, -0.9012F, 1.6951F }, .link = { { 483, 1 }, { 484, 2 } } },   // diddy_gun (SPECIAL_N_DANGER 0x1E3 -> its state 1, SPECIAL_N_BLOW -> 2: sp_diddy_n_charge 384 / 434)
    // family A (PB-U-PROPS-A, claim ult.props.follow-a)
    { .mode = PRP_PATH, .joint = "haver", .off = { 0.0F, 0.0F, 25.0F }, .anchor = "sword" },   // ike_sword (Aether: the clip from the owner's sword joint of the generate through frame 24, then the owner's HaveR it catches it with: sp_ike_uphit, exact)
    { .mode = PRP_FOLLOW, .vis_set = 0x059ae5c70FULL, .vis_shown = 0x047f9000cfULL },   // roy_sword (the "sword" set's shown option)
    { .mode = PRP_FOLLOW, .vis_set = 0x059ae5c70FULL, .vis_shown = 0x0f125920acULL },   // chrom_sword
    { .mode = PRP_FOLLOW },   // metaknight_mantle
    { .mode = PRP_FOLLOW },   // lucina_mask
    { .mode = PRP_FOLLOW },   // wiifit_balanceboard
    { .mode = PRP_FOLLOW },   // wiifit_wiibo
    { .mode = PRP_FOLLOW },   // littlemac_sweatlittlemac
    { .mode = PRP_FOLLOW },   // littlemac_throwsweat
    // family C (PB-U-PROPS-C): the air tether ropes (claim ult.props.tether-rope): the hand joint the rope leaves, an ordinal id, hang frame, REACH ticks, REACH frames
    { .mode = PRP_TETHER, .joint = "havel", .ord = 1, .tfr = 12, .nreach = 2, .rf = { 3, 7 } },   // jack_wirerope
    { .mode = PRP_TETHER, .joint = "0x9338147ee", .ord = 1, .tfr = 23, .nreach = 1, .rf = { 23, 0 } },   // lucas_himohebi2
    { .mode = PRP_TETHER, .joint = "grass", .ord = 1, .tfr = 7, .hide0 = 1 },   // pfushigisou_vine
    { .mode = PRP_TETHER, .joint = "havel", .ord = 1, .tfr = 10, .nreach = 2, .rf = { 2, 5 } },   // shizue_fishingline
    { .mode = PRP_TETHER },   // simon_whipwire (not listed by the probe: a cosmetic id; no joint, so no rope line: the whip model hangs)
    { .mode = PRP_TETHER },   // richter_whipwire
    // the grab articles: the beam is a tether rope in the air lasso (HANG 5 at clip frame 5, REWIND 6: sp_samus_tether 454 / 574) and takes its PULL (4) with the owner's
    // CATCH_PULL / CATCH_DASH_PULL (sp_samus_grapple_air1 408); the hookshot's statuses are its scripts' (SHOOT, REWIND) and PULL with the owner's
    { .mode = PRP_TETHER, .link = { { UST_CATCH_PULL, 4 }, { UST_CATCH_DASH_PULL, 4 } }, .ord = 1, .tfr = 5 },   // samus_gbeam
    { .mode = PRP_TETHER, .link = { { UST_CATCH_PULL, 4 }, { UST_CATCH_DASH_PULL, 4 } }, .ord = 1, .tfr = 5 },   // samusd_gbeam
    { .mode = PRP_HAND, .joint = "haver", .link = { { UST_CATCH_PULL, 4 }, { UST_CATCH_DASH_PULL, 4 } }, .ord = 1 },   // toonlink_hookshot
    { .mode = PRP_HAND, .joint = "haver", .ord = 1 },   // toonlink_hookshot_hand
    { .mode = PRP_HAND, .joint = "haver", .link = { { UST_CATCH_PULL, 4 }, { UST_CATCH_DASH_PULL, 4 } }, .ord = 1 },   // younglink_hookshot
    { .mode = PRP_HAND, .joint = "haver", .ord = 1 },   // younglink_hookshot_hand
    { .mode = PRP_HAND, .joint = "haver", .link = { { 56, 1 } }, .ord = 1, .hand_st = 248 },   // lucas_himohebi (the tether's hook flies on HaveR; the grab's rope takes its state 1 with CATCH_PULL 56)
    { .mode = PRP_TARGET, .link = { { 482, 1 } }, .ord = 1, .mot = 0x6e8e5a1abULL },   // sonic_homingtarget (SPECIAL_N_HOMING 482 -> its state 1: sp_sonic_homing_hit 399 / 400)
    // Family B (place rule and constants fitted per prop, claims ult.props.held-*, ult.props.hulahoop)
    { .mode = PRP_HAND, .joint = "haver", .off = { 10.1472F, -3.4351F, 0.7071F }, .flags = PRP_F_ENDLINK },   // pit_bow
    { .mode = PRP_HAND, .joint = "haver", .off = { 10.1472F, -3.4351F, 0.7071F }, .flags = PRP_F_ENDLINK },   // pitb_bow
    { .mode = PRP_HAND, .joint = "havel", .off = { 0.88F, 0.2047F, 1.5242F }, .flags = PRP_F_OWNERVIS },   // sheik_needlehave
    { .mode = PRP_HAND, .joint = "trans", .flags = PRP_F_LATE | PRP_F_SAMESTATUS, .wflag = 0x20000006u, .wflag_motion = "attack_air_f" },   // murabito_slingshot
    { .mode = PRP_ROOT, .flags = PRP_F_LATE | PRP_F_SAMESTATUS, .map_from = "attack_s3_s", .map_to = "s" },   // murabito_umbrella
    { .mode = PRP_HAND, .joint = "trans", .flags = PRP_F_LATE | PRP_F_OWNMOTION },   // murabito_butterflynet
    { .mode = PRP_HAND, .joint = "rot", .flags = PRP_F_SHOOT | PRP_F_OWNRATE | PRP_F_SITUATION, .fly = { 2.24F, 0.06F, 0.94F, 55.0F, 0.5F, 20.0F }, .st_motion = { NULL, NULL, "break" } },   // wiifit_hulahoop
    { .mode = PRP_ROOT, .ord = 1 },   // krool_backpack (at his place, its own motions start / fly / top / fall / landing by the statuses his up special asks; in the weapons' ordinal: sp_krool_s_up2)
    { .mode = PRP_HAND, .joint = "trans", .flags = PRP_F_LATE | PRP_F_SAMESTATUS },   // shizue_slingshot
};

static bool prp_kind(s32 kind) { return (kind & ~0xFFFF) == PRP_BIT; }
static const UltWeaponDef *prp_def_of_kind(s32 kind)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsPRP); i++)
        if (kWeaponsPRP[i].kind == kind) return &kWeaponsPRP[i];
    return NULL;
}
static const PrpRow *prp_row(s32 kind)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsPRP); i++)
        if (kWeaponsPRP[i].kind == kind) return &kPrp[i];
    return NULL;
}
