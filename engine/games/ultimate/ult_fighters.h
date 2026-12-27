// ult_fighters.h — Ultimate's (13.0.2) fighter kinds by index, as a static table.
//
// The order is fighter_param.prc's fighter_param_table (FIGHTER_KIND_*: `ultimatetool kinds`), which the
// loader reads at run time (ult_game_kind_name). The frontend needs the names without the game data (a
// spectator's content table carries kinds, and the manifest's test checks each appears), so
// they are listed here; session_content_load checks the table against the loader's and leaves Ultimate
// out if they disagree (another version of the game).
#pragma once

#define ULT_NKINDS 94

static const char *const kUltKindNames[ULT_NKINDS] = {
    "mario", "donkey", "link", "samus", "yoshi", "kirby", "fox", "pikachu", "luigi", "ness",
    "captain", "purin", "peach", "koopa", "popo", "nana", "sheik", "zelda", "mariod", "pichu",
    "falco", "marth", "younglink", "ganon", "mewtwo", "roy", "gamewatch", "metaknight", "pit", "szerosuit",
    "wario", "snake", "ike", "pzenigame", "pfushigisou", "plizardon", "diddy", "lucas", "sonic", "dedede",
    "pikmin", "lucario", "robot", "toonlink", "wolf", "murabito", "rockman", "wiifit", "rosetta", "littlemac",
    "gekkouga", "palutena", "pacman", "reflet", "shulk", "koopajr", "duckhunt", "ryu", "cloud", "kamui",
    "bayonetta", "inkling", "ridley", "simon", "krool", "shizue", "gaogaen", "packun", "jack", "brave",
    "buddy", "dolly", "master", "tantan", "pickel", "demon", "trail", "eflame", "elight", "edge",
    "miifighter", "miiswordsman", "miigunner", "samusd", "daisy", "lucina", "chrom", "pitb", "ken", "richter",
    "koopag", "miienemyf", "miienemys", "miienemyg",
};

#define ULT_KIND_BRAVE 69   // kUltKindNames[69] (ult_brave.c: Speed Up scales his params, ult_fp)
#define ULT_KIND_SHULK 54   // kUltKindNames[54] (ult_shulk.c: the Monado arts scale his params, ult_fp)
#define ULT_KIND_CLOUD 58   // kUltKindNames[58] (ult_meters.c: Limit Break's light weight table scales his params, ult_fp)

// Characters past the table: a companion body's (ARCHITECTURE §2.9), loaded from an article's own model
// and motions under its fighter's folder ("<fighter>/<part>", ult_fighter_load).
#define ULT_KIND_TICO ULT_NKINDS   // Rosalina's Luma: fighter/rosetta/{model,motion}/tico (ult_tico.c)
#define ULT_NKINDS_ALL (ULT_NKINDS + 1)

// The loader's name for a kind (a table fighter's folder, or "<fighter>/<part>"), NULL past them.
static inline const char *ult_kind_name(int kind)
{
    return kind >= 0 && kind < ULT_NKINDS ? kUltKindNames[kind] : kind == ULT_KIND_TICO ? "rosetta/tico" : 0;
}
