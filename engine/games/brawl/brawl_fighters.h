// brawl_fighters.h — vanilla Brawl fighters: cache name (the game's ftKind name, as the Dolphin
// probe prints it), ftKind, disc folder, moveset file and animation file(s).
// Folder and file names are the disc's (fighter/<dir>/Fit<Pac>.pac, Fit<Pac>MotionEtc.pac or
// Fit<Pac>Motion.pac + Fit<Pac>Etc.pac); ftKind values are BrawlHeaders ft/ft_entry.h.
// Nana (ftKind 0x10) has no files of her own: she runs Popo's moveset and animations (her entry names
// Popo's files; her model is the second one in his costume files, brawl_model.c).
// Wario-Man has his own moveset but uses Wario's animations.
#pragma once

typedef struct BrawlFighterFiles {
    const char *name;     // cache/brawl/fighters/<name>.json
    int kind;             // ftKind
    const char *dir;      // fighter/<dir>/
    const char *pac;      // Fit<pac>.pac
    const char *motion;   // animation archive (under fighter/<motion_dir or dir>/)
    const char *motion_dir;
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

static inline const BrawlFighterFiles *brawl_fighter_by_name(const char *name)
{
    for (int i = 0; i < BRAWL_NFIGHTERS; i++) {
        const char *a = kBrawlFighters[i].name, *b = name;
        while (*a && (*a == *b || *a - 32 == *b)) a++, b++;
        if (!*a && !*b) return &kBrawlFighters[i];
    }
    return 0;
}
