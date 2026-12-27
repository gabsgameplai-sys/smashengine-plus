// melee_fighters.h — the fighter data files on a Melee disc: cache name, Pl<Xx>.dat, ftData root.
#pragma once

// ref: melee src/melee/ft/kinds/*/ *_Init_DatFilename and *_Init_DataName
static const struct { const char *name, *file, *root; } kMeleeFighters[] = {
    { "mario", "PlMr.dat", "ftDataMario" }, { "fox", "PlFx.dat", "ftDataFox" },
    { "captain", "PlCa.dat", "ftDataCaptain" }, { "donkey", "PlDk.dat", "ftDataDonkey" },
    { "kirby", "PlKb.dat", "ftDataKirby" }, { "koopa", "PlKp.dat", "ftDataKoopa" },
    { "link", "PlLk.dat", "ftDataLink" }, { "seak", "PlSk.dat", "ftDataSeak" },
    { "ness", "PlNs.dat", "ftDataNess" }, { "peach", "PlPe.dat", "ftDataPeach" },
    { "popo", "PlPp.dat", "ftDataPopo" }, { "nana", "PlNn.dat", "ftDataNana" },
    { "pikachu", "PlPk.dat", "ftDataPikachu" }, { "samus", "PlSs.dat", "ftDataSamus" },
    { "yoshi", "PlYs.dat", "ftDataYoshi" }, { "purin", "PlPr.dat", "ftDataPurin" },
    { "mewtwo", "PlMt.dat", "ftDataMewtwo" }, { "luigi", "PlLg.dat", "ftDataLuigi" },
    { "mars", "PlMs.dat", "ftDataMars" }, { "zelda", "PlZd.dat", "ftDataZelda" },
    { "clink", "PlCl.dat", "ftDataClink" }, { "drmario", "PlDr.dat", "ftDataDrmario" },
    { "falco", "PlFc.dat", "ftDataFalco" }, { "pichu", "PlPc.dat", "ftDataPichu" },
    { "gamewatch", "PlGw.dat", "ftDataGamewatch" }, { "ganon", "PlGn.dat", "ftDataGanon" },
    { "emblem", "PlFe.dat", "ftDataEmblem" }, { "gkoopa", "PlGk.dat", "ftDataGkoopa" },
    { "boy", "PlBo.dat", "ftDataBoy" }, { "girl", "PlGl.dat", "ftDataGirl" },
    { "sandbag", "PlSb.dat", "ftDataSandbag" }, { "masterhand", "PlMh.dat", "ftDataMasterhand" },
    { "crazyhand", "PlCh.dat", "ftDataCrazyhand" },
};

// Costumes per fighter kind, in kMeleeFighters order (ref: melee src/melee/ft/ftdata.c
// CostumeListsForeachCharacter: each kind's ft*_Init_CostumeStrings table). Mr. Game & Watch's
// four share one file. The render-side importer (melee_model.c) has the files.
static const unsigned char kMeleeCostumeCount[] = {
    5, 4, 6, 5, 6, 4, 5, 5, 4, 5, 4, 4, 4, 5, 6, 5, 4, 4, 5, 5, 5, 5, 4, 4, 4, 5, 5, 1, 1, 1, 1, 1, 1,
};
static inline int melee_fighter_costumes(int kind)
{
    return kind >= 0 && kind < (int)sizeof kMeleeCostumeCount ? kMeleeCostumeCount[kind] : 0;
}

// The game's FighterKind of an entry of kMeleeFighters: the row of PlCo.dat's per-kind tables (parts tables, optional parts) and the
// kind number a FigaTree records. The first 27 agree; the game orders the last six Master Hand, Crazy Hand, Boy, Girl, Giga Bowser,
// Sandbag (ref: melee src/melee/ft/forward.h FighterKind), the list above Giga Bowser, Boy, Girl, Sandbag, Master Hand, Crazy Hand.
static inline unsigned melee_ft_row(int kind)
{
    static const unsigned char kLast[] = { 31, 29, 30, 32, 27, 28 };   // gkoopa boy girl sandbag masterhand crazyhand
    return kind >= 27 && kind < 33 ? kLast[kind - 27] : (unsigned)kind;
}
