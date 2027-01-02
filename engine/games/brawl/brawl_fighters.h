// brawl_fighters.h — vanilla Brawl fighters: cache name (the game's ftKind name, as the Dolphin
// probe prints it), ftKind, disc folder, moveset file and animation file(s).
// Folder and file names are the disc's (fighter/<dir>/Fit<Pac>.pac, Fit<Pac>MotionEtc.pac or
// Fit<Pac>Motion.pac + Fit<Pac>Etc.pac); ftKind values are BrawlHeaders ft/ft_entry.h.
// Nana (ftKind 0x10) has no files of her own: she runs Popo's moveset and animations (her entry names
// Popo's files; her model is the second one in his costume files, brawl_model.c).
// Wario-Man has his own moveset but uses Wario's animations.
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef struct BrawlFighterFiles {
    const char *name;     // cache/brawl/fighters/<name>.json
    int kind;             // ftKind
    const char *dir;      // fighter/<dir>/
    const char *pac;      // Fit<pac>.pac
    const char *motion;   // animation archive (under fighter/<motion_dir or dir>/)
    const char *motion_dir;
    bool mod;             // supplied by an installed Brawl mod (Project REX), not the disc
    int menu_id;          // mod fighters: the pack's cosmetic (select art) id; vanilla: from brawl_model.c kMenuId
} BrawlFighterFiles;

static const BrawlFighterFiles kBrawlFighters[] = {
    { "mario", 0x00, "mario", "Mario", "FitMarioMotionEtc.pac", 0 },
    { "donkey", 0x01, "donkey", "Donkey", "FitDonkeyMotionEtc.pac", 0 },
    { "link", 0x02, "link", "Link", "FitLinkMotionEtc.pac", 0 },
    { "samus", 0x03, "samus", "Samus", "FitSamusMotionEtc.pac", 0 },
    { "yoshi", 0x04, "yoshi", "Yoshi", "FitYoshiMotionEtc.pac", 0 },
    { "kirby", 0x05, "kirby", "Kirby", "FitKirbyMotionEtc.pac", 0 },
    { "fox", 0x06, "fox", "Fox", "FitFoxMotionEtc.pac", 0 },
    { "pikachu", 0x07, "pikachu", "Pikachu", "FitPikachuMotionEtc.pac", 0 },
    { "luigi", 0x08, "luigi", "Luigi", "FitLuigiMotionEtc.pac", 0 },
    { "captain", 0x09, "captain", "Captain", "FitCaptainMotionEtc.pac", 0 },
    { "ness", 0x0A, "ness", "Ness", "FitNessMotionEtc.pac", 0 },
    { "koopa", 0x0B, "koopa", "Koopa", "FitKoopaMotion.pac", 0 },
    { "peach", 0x0C, "peach", "Peach", "FitPeachMotionEtc.pac", 0 },
    { "zelda", 0x0D, "zelda", "Zelda", "FitZeldaMotionEtc.pac", 0 },
    { "sheik", 0x0E, "sheik", "Sheik", "FitSheikMotionEtc.pac", 0 },
    { "popo", 0x0F, "popo", "Popo", "FitPopoMotionEtc.pac", 0 },
    { "nana", 0x10, "popo", "Popo", "FitPopoMotionEtc.pac", 0 },   // Popo's moveset and animations
    { "marth", 0x11, "marth", "Marth", "FitMarthMotionEtc.pac", 0 },
    { "gamewatch", 0x12, "gamewatch", "GameWatch", "FitGameWatchMotionEtc.pac", 0 },
    { "falco", 0x13, "falco", "Falco", "FitFalcoMotionEtc.pac", 0 },
    { "ganon", 0x14, "ganon", "Ganon", "FitGanonMotionEtc.pac", 0 },
    { "wario", 0x15, "wario", "Wario", "FitWarioMotionEtc.pac", 0 },
    { "metaknight", 0x16, "metaknight", "Metaknight", "FitMetaknightMotionEtc.pac", 0 },
    { "pit", 0x17, "pit", "Pit", "FitPitMotionEtc.pac", 0 },
    { "szerosuit", 0x18, "szerosuit", "SZerosuit", "FitSZerosuitMotionEtc.pac", 0 },
    { "pikmin", 0x19, "pikmin", "Pikmin", "FitPikminMotionEtc.pac", 0 },
    { "lucas", 0x1A, "lucas", "Lucas", "FitLucasMotionEtc.pac", 0 },
    { "diddy", 0x1B, "diddy", "Diddy", "FitDiddyMotionEtc.pac", 0 },
    { "poketrainer", 0x1C, "poketrainer", "PokeTrainer", "FitPokeTrainerMotionEtc.pac", 0 },
    { "pokelizardon", 0x1D, "pokelizardon", "PokeLizardon", "FitPokeLizardonMotionEtc.pac", 0 },
    { "pokezenigame", 0x1E, "pokezenigame", "PokeZenigame", "FitPokeZenigameMotionEtc.pac", 0 },
    { "pokefushigisou", 0x1F, "pokefushigisou", "PokeFushigisou", "FitPokeFushigisouMotionEtc.pac", 0 },
    { "dedede", 0x20, "dedede", "Dedede", "FitDededeMotionEtc.pac", 0 },
    { "lucario", 0x21, "lucario", "Lucario", "FitLucarioMotionEtc.pac", 0 },
    { "ike", 0x22, "ike", "Ike", "FitIkeMotionEtc.pac", 0 },
    { "robot", 0x23, "robot", "Robot", "FitRobotMotionEtc.pac", 0 },
    { "purin", 0x25, "purin", "Purin", "FitPurinMotionEtc.pac", 0 },
    { "toonlink", 0x29, "toonlink", "ToonLink", "FitToonLinkMotionEtc.pac", 0 },
    { "wolf", 0x2C, "wolf", "Wolf", "FitWolfMotionEtc.pac", 0 },
    { "snake", 0x2E, "snake", "Snake", "FitSnakeMotionEtc.pac", 0 },
    { "sonic", 0x2F, "sonic", "Sonic", "FitSonicMotionEtc.pac", 0 },
    { "gkoopa", 0x30, "gkoopa", "GKoopa", "FitGKoopaMotion.pac", 0 },
    { "warioman", 0x31, "warioman", "WarioMan", "FitWarioMotionEtc.pac", "wario" },
    { "zako_boy", 0x32, "zakoboy", "ZakoBoy", "FitZakoBoyMotion.pac", 0 },
    { "zako_girl", 0x33, "zakogirl", "ZakoGirl", "FitZakoGirlMotion.pac", 0 },
    { "zako_child", 0x34, "zakochild", "ZakoChild", "FitZakoChildMotion.pac", 0 },
    { "zako_ball", 0x35, "zakoball", "ZakoBall", "FitZakoBallMotion.pac", 0 },
};
#define BRAWL_NFIGHTERS ((int)(sizeof kBrawlFighters / sizeof kBrawlFighters[0]))

// Project REX's added fighters (BrawlEx's ftKind table, its FighterConfig files under
// /REX_/PF/BrawlEx/FighterConfig). They only exist when the mod's sd.raw is installed and the
// moveset file Fit<Pac>.pac is found (brawl_fighter_available); Shredder is listed for its slot
// but is absent from the released pack. File names match case-insensitively.
static const BrawlFighterFiles kBrawlModFighters[] = {
    { "waluigi",    0x28, "waluigi",    "Waluigi",    "FitWaluigiMotionEtc.pac",    0, true, 68 },
    { "geno",       0x55, "geno",       "Geno",       "FitGenoMotionEtc.pac",       0, true, 72 },
    { "waddle",     0x74, "waddle",     "Waddle",     "FitWaddleMotionEtc.pac",     0, true, 119 },
    { "shovel",     0xB7, "shovel",     "Shovel",     "FitShovelMotion.pac",        0, true, 165 },
    { "chief",      0xBF, "chief",      "Chief",      "FitChiefMotion.pac",         0, true, 168 },
    { "vectorman",  0x7E, "vectorman",  "Vectorman",  "FitVectormanMotionEtc.pac",  0, true, 78 },
    { "sukapon",    0x51, "sukapon",    "Sukapon",    "FitSukaponMotion.pac",       0, true, 76 },
    { "zeraora",    0x72, "zeraora",    "Zeraora",    "FitZeraoraMotionEtc.pac",    0, true, 125 },
    { "alucard",    0xAC, "alucard",    "Alucard",    "FitAlucardMotionEtc.pac",    0, true, 131 },
    { "deathborn",  0x85, "deathborn",  "Deathborn",  "FitDeathbornMotionEtc.pac",  0, true, 82 },
    { "dragonking", 0xCC, "dragonking", "DragonKing", "FitDragonKingMotionEtc.pac", 0, true, 178 },
    { "ridley",     0x2A, "ridley",     "Ridley",     "FitRidleyMotionEtc.pac",     0, true, 122 },
    { "lucina",     0x4B, "lucina",     "Lucina",     "FitLucinaMotionEtc.pac",     0, true, 75 },
    { "sora",       0xA2, "sora",       "Sora",       "FitSoraMotionEtc.pac",       0, true, 160 },
    { "wiifit",     0x7F, "wiifit",     "WiiFit",     "FitWiiFitMotionEtc.pac",     0, true, 88 },
    { "knuckles",   0x2D, "knuckles",   "Knuckles",   "FitKnucklesMotion.pac",      0, true, 42 },
    { "tails",      0x73, "tails",      "Tails",      "FitTailsMotionEtc.pac",      0, true, 94 },
    { "shadow",     0x4D, "shadow",     "Shadow",     "FitShadowMotionEtc.pac",     0, true, 146 },
    { "darksamus",  0x40, "darksamus",  "DarkSamus",  "FitDarkSamusMotionEtc.pac",  0, true, 107 },
    { "daisy",      0x5E, "daisy",      "Daisy",      "FitDaisyMotion.pac",         0, true, 103 },
    { "shredder",   0x93, "shredder",   "Shredder",   "FitShredderMotionEtc.pac",   0, true, -1 },
};
#define BRAWL_NMODFIGHTERS ((int)(sizeof kBrawlModFighters / sizeof kBrawlModFighters[0]))
#define BRAWL_NTOTALFIGHTERS (BRAWL_NFIGHTERS + BRAWL_NMODFIGHTERS)

static inline bool brawl_name_eq_ci(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        const char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a;
        const char y = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;
        if (x != y) return false;
    }
    return !*a && !*b;
}

static inline const BrawlFighterFiles *brawl_fighter_by_name(const char *name)
{
    if (!name) return 0;
    for (int i = 0; i < BRAWL_NFIGHTERS; i++)
        if (brawl_name_eq_ci(kBrawlFighters[i].name, name)) return &kBrawlFighters[i];
    for (int i = 0; i < BRAWL_NMODFIGHTERS; i++)
        if (brawl_name_eq_ci(kBrawlModFighters[i].name, name)) return &kBrawlModFighters[i];
    return 0;
}

static inline const BrawlFighterFiles *brawl_fighter_by_kind(int kind)
{
    for (int i = 0; i < BRAWL_NFIGHTERS; i++)
        if (kBrawlFighters[i].kind == kind) return &kBrawlFighters[i];
    for (int i = 0; i < BRAWL_NMODFIGHTERS; i++)
        if (kBrawlModFighters[i].kind == kind) return &kBrawlModFighters[i];
    return 0;
}

static inline const BrawlFighterFiles *brawl_fighter_at(int i)
{
    return i >= 0 && i < BRAWL_NFIGHTERS ? &kBrawlFighters[i] : i >= BRAWL_NFIGHTERS && i < BRAWL_NTOTALFIGHTERS ? &kBrawlModFighters[i - BRAWL_NFIGHTERS] : 0;
}

static inline const char *brawl_fighter_kind_name(int kind)
{
    const BrawlFighterFiles *ff = brawl_fighter_by_kind(kind);
    return ff ? ff->name : 0;
}

static inline const char *brawl_fighter_name_of_kind(int kind, bool *mod)
{
    const BrawlFighterFiles *ff = brawl_fighter_by_kind(kind);
    if (mod) *mod = ff && ff->mod;
    return ff ? ff->name : 0;
}

// A Brawl mod fighter's portrait_bake.toml key: "rex:<display name in snake_case>" (the pack's table keys, e.g.
// "Bandana Dee" -> "rex:bandana_dee"). False (buf untouched) for vanilla fighters and kinds the mod does not add.
static inline bool brawl_mod_spec_id(int kind, const char *display, char *buf, size_t n)
{
    const BrawlFighterFiles *ff = brawl_fighter_by_kind(kind);
    if (!ff || !ff->mod || !buf || n <= 4 || !display) return false;
    size_t k = 4;
    bool sep = false;
    buf[0] = 'r', buf[1] = 'e', buf[2] = 'x', buf[3] = ':';
    for (const char *p = display; *p && k + 1 < n; p++) {
        const char c = *p >= 'A' && *p <= 'Z' ? (char)(*p - 'A' + 'a') : *p;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            buf[k++] = c, sep = false;
        } else if (!sep && k > 4) {
            buf[k++] = '_', sep = true;
        }
    }
    while (k > 4 && buf[k - 1] == '_') k--;
    buf[k] = 0;
    return k > 4;
}
