#!/usr/bin/env python3
"""SSB64: stages and music for the inventory (inv_common.py).

    python3 tools/inventory/inv_ssb64.py

SSB64 (the US ROM, read only):
  - stages: every ground kind (decomp src/gr/grdef.h nGRKind*), names from the decomp's comments and the US
    stage select; the 9 VS stages map to the engine's "ssb64:<gkind>". Icons: the stage select's sprites in
    relocData file 30 (MNMaps: src/relocData/30_MNMaps.spritelist, mnmaps.c), decoded with
    n64rom.py's pure-Python ROM reader (VPK0, relocations, libultra Sprites).
  - music: the 47 BGM ids (decomp src/gm/gmsound.h gmMusicID; titles are its comments), each stage's track from
    its map file's bgm_id (src/relocData/*Map.c). Sequenced (S1_music.sbk, compressed MIDI): the engine has
    no sequencer, so no clips.
"""
import argparse
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import inv_common as C  # noqa: E402
from n64rom import Rom, decode_sprite, write_png  # noqa: E402

SSB64_ROM = os.path.join(C.STUFF, 'smash_64.z64')
TMPD = os.path.join(C.TMP, 'ssb64')

# --- vanilla tables (decomp) -----------------------------------------------------------------------

# ref: ssb64 src/gm/gmsound.h gmMusicID (index = BGM id); titles are the enum's comments
BGM = [
    ('Pupupu', 'Dream Land'), ('Zebes', 'Planet Zebes'), ('Inishie', 'Mushroom Kingdom'),
    ('InishieHurry', 'Mushroom Kingdom (Hurry Up!)'), ('Sector', 'Sector Z'), ('Jungle', 'Congo Jungle'),
    ('Castle', "Peach's Castle"), ('Yamabuki', 'Saffron City'), ('Yoster', "Yoshi's Island"),
    ('Hyrule', 'Hyrule Castle'), ('BattleSelect', 'Character / Stage Select'), ('WinDefault', 'Victory Fanfare (default)'),
    ('WinMario', 'Mario Victory'), ('WinMetroid', 'Samus Victory'), ('WinDonkey', 'Donkey Kong Victory'),
    ('WinKirby', 'Kirby Victory'), ('WinFox', 'Fox Victory'), ('WinMother', 'Ness Victory'), ('WinYoshi', 'Yoshi Victory'),
    ('WinFZero', 'Captain Falcon Victory'), ('WinPMonsters', 'Pokémon Victory'), ('WinZelda', 'Link Victory'),
    ('Results', 'VS Mode Results'), ('BossStage', 'Final Stage Card (VS. Master Hand)'),
    ('BossEntry', 'Master Hand Appears'), ('Last', 'Final Destination'), ('1PBonusStage', 'Bonus Stage'),
    ('1PStageClear', '1P Game Stage Cleared'), ('1PBonusStageClear', 'Bonus Stage Cleared'),
    ('1PGameClear', 'Final Stage Cleared'), ('1PBonusStageFailure', 'Bonus Stage Failed'),
    ('1PGameEndChoice', 'Continue?'), ('1PGameOver', 'Game Over'), ('Opening', 'Opening Movie'),
    ('Explain', 'How to Play'), ('1PIntro', '1P Game Stage Cards'), ('Zako', 'Battlefield (Duel Zone)'),
    ('Metal', 'Meta Crystal'), ('Ending', 'Ending Movie'), ('Staffroll', 'Credits'), ('Message', 'Secret Found'),
    ('1PChallenger', 'Challenger Approaching'), ('TrainingMode', 'Training Mode'), ('Data', 'Character Data / VS Records'),
    ('ModeSelect', 'Main Menu'), ('Hammer', 'Hammer'), ('Star', 'Star (Invincible)'),
]
# ref: ssb64 src/gr/grdef.h nGRKind* (index = ground kind), US names; bgm from src/relocData/<n>_GR<Name>Map.c
# bgm_id; kind: vs / 1p / test. Bonus stages are added below.
STAGES = [
    ('Castle', "Peach's Castle", 'Castle', 'vs'), ('Sector', 'Sector Z', 'Sector', 'vs'),
    ('Jungle', 'Congo Jungle', 'Jungle', 'vs'), ('Zebes', 'Planet Zebes', 'Zebes', 'vs'),
    ('Hyrule', 'Hyrule Castle', 'Hyrule', 'vs'), ('Yoster', "Yoshi's Island", 'Yoster', 'vs'),
    ('Pupupu', 'Dream Land', 'Pupupu', 'vs'), ('Yamabuki', 'Saffron City', 'Yamabuki', 'vs'),
    ('Inishie', 'Mushroom Kingdom', 'Inishie', 'vs'),
    ('PupupuSmall', 'Dream Land (beta 1)', 'Pupupu', 'test'), ('PupupuNew', 'Dream Land (beta 2, test stage)', 'Pupupu', 'test'),
    ('Explain', 'How to Play', 'Explain', '1p'), ('YosterSmall', "Mini Yoshi's Island (1P Game)", 'Yoster', '1p'),
    ('Metal', 'Meta Crystal', 'Metal', '1p'), ('Zako', 'Duel Zone', 'Zako', '1p'),
    ('Bonus3', 'Race to the Finish', '1PBonusStage', '1p'), ('Last', 'Final Destination', 'BossEntry', '1p'),
]
BONUS_CHARS = ['Mario', 'Fox', 'Donkey', 'Samus', 'Luigi', 'Link', 'Yoshi', 'Captain', 'Kirby', 'Pikachu', 'Purin', 'Ness']
BONUS_NAMES = ['Mario', 'Fox', 'Donkey Kong', 'Samus', 'Luigi', 'Link', 'Yoshi', 'Captain Falcon', 'Kirby', 'Pikachu',
               'Jigglypuff', 'Ness']
for _k, (_c, _n) in enumerate(zip(BONUS_CHARS, BONUS_NAMES)):
    STAGES.append(('Bonus1' + _c, 'Break the Targets: ' + _n, '1PBonusStage', '1p'))
for _k, (_c, _n) in enumerate(zip(BONUS_CHARS, BONUS_NAMES)):
    STAGES.append(('Bonus2' + _c, 'Board the Platforms: ' + _n, '1PBonusStage', '1p'))
EXTRA_TRACKS = {'Inishie': ['InishieHurry'], 'Last': ['Last']}   # Mushroom Kingdom's hurry song; FD's song after the entry
SERIES = {'Castle': 'Mario', 'Sector': 'Star Fox', 'Jungle': 'Donkey Kong', 'Zebes': 'Metroid', 'Hyrule': 'Zelda',
          'Yoster': 'Yoshi', 'Pupupu': 'Kirby', 'Yamabuki': 'Pokémon', 'Inishie': 'Mario'}
# the stage select's icons: MNMaps (relocData file 30) sprites in its .spritelist order (mnmaps.c
# mnMapsMakeStageIcons: llMNMaps<Name>Sprite), by ground kind
MNMAPS_FILE = 30
MNMAPS_ORDER = ['PeachsCastleText', 'SectorZText', 'CongoJungleText', 'PlanetZebesText', 'HyruleCastleText',
                'YoshisIslandText', 'SaffronCityText', 'MushroomKingdomText', 'DreamLandText', 'Cursor', 'QuestionMark',
                'StageSelectText', 'WoodenCircle', 'PlateRight', 'PlateMiddle', 'PlateLeft', 'PeachsCastle', 'SectorZ',
                'CongoJungle', 'PlanetZebes', 'HyruleCastle', 'YoshisIsland', 'SaffronCity', 'MushroomKingdom',
                'DreamLand', 'Tiles', 'RandomSmall', 'RandomBig']
MNMAPS_ICON = {'Castle': 'PeachsCastle', 'Sector': 'SectorZ', 'Jungle': 'CongoJungle', 'Zebes': 'PlanetZebes',
               'Hyrule': 'HyruleCastle', 'Yoster': 'YoshisIsland', 'Pupupu': 'DreamLand', 'Yamabuki': 'SaffronCity',
               'Inishie': 'MushroomKingdom'}

SEQ_GAP = 'sequenced music (compressed MIDI on S1_music.sbk instruments); the engine has no N64 sequencer yet, so no preview'


def sprites_in(rom, fva, size):
    """Every libultra Sprite struct in a loaded file, in file order (w, h, bitmaps and pointers consistent;
    scale 1.0). Sprite structs follow their bitmaps, so file order is the .spritelist order."""
    out = []
    for o in range(0, size - 0x44, 4):
        v = fva + o
        w, h, nb = rom.s16(v + 4), rom.s16(v + 6), rom.s16(v + 0x28)
        if not (0 < w <= 512 and 0 < h <= 512 and 0 < nb <= 256):
            continue
        fmt, siz, bm = rom.u8(v + 0x30), rom.u8(v + 0x31), rom.u32(v + 0x34)
        if fmt > 4 or siz > 3 or not (fva <= bm < fva + size):
            continue
        if rom.u32(v + 8) != 0x3F800000 or rom.u32(v + 12) != 0x3F800000:
            continue
        out.append(v)
    return out


def sprite_png(rom, v, path, scale=3):
    """Decode a Sprite to a PNG, scaled up (nearest) so the page's thumbnail isn't a speck. False if it didn't decode."""
    r = decode_sprite(rom, v)
    if not r:
        return False
    w, h, px = r
    raw = path + '.raw.png'
    write_png(raw, w, h, px)
    if scale > 1:
        subprocess.run(['magick', raw, '-filter', 'point', '-resize', '%d%%' % (scale * 100), path], check=False)
        os.remove(raw)
    else:
        os.replace(raw, path)
    return os.path.exists(path)


# --- SSB64 -------------------------------------------------------------------------------------------

def do_ssb64():
    inv = C.Inv('ssb64', notes='US ROM. Stages: every ground kind (decomp grdef.h); icons from the stage select (MNMaps, '
                'file 30) for the 9 VS stages. Music: 47 BGM ids (gmsound.h), sequenced, so no previews.')
    rom = Rom(SSB64_ROM)
    icons = {}
    try:
        rom.reset()
        f = rom.load(MNMAPS_FILE)
        size = rom.entry(MNMAPS_FILE)[5] * 4
        sp = sprites_in(rom, f, size)
        if len(sp) == len(MNMAPS_ORDER):
            byname = dict(zip(MNMAPS_ORDER, sp))
            os.makedirs(TMPD, exist_ok=True)
            for kind, name in MNMAPS_ICON.items():
                p = os.path.join(TMPD, 'icon_%s.png' % kind)
                if sprite_png(rom, byname[name], p):
                    icons[kind] = p
        else:
            inv.gap('image', 'MNMaps', 'found %d sprites in file 30, expected %d' % (len(sp), len(MNMAPS_ORDER)))
    except Exception as e:   # noqa: BLE001
        inv.gap('image', 'MNMaps', 'file 30 did not load: %s' % e)
    stage_tracks = {}
    for gk, (name, title, bgm, kind) in enumerate(STAGES):
        tracks = [bgm] + EXTRA_TRACKS.get(name, [])
        tracks = list(dict.fromkeys(tracks))
        for t in tracks:
            stage_tracks.setdefault(t, []).append(name)
        img = inv.image(icons[name], name) if name in icons else None
        notes = {'vs': '', '1p': '1P mode / bonus stage (not on the VS stage select)',
                 'test': 'unused beta stage (not on any menu)'}[kind]
        if name == 'Last':
            notes += '; its map file names Master Hand Appears, then Final Destination plays'
        # the engine plays the VS stages and Meta Crystal (fsession.c kSSB64VSStages)
        playable = kind == 'vs' or name == 'Metal'
        inv.stage(name, title, internal='nGRKind%s (gkind %d)' % (name, gk), engine='ssb64:%d' % gk if playable else None,
                  image=img, image_kind='icon', tracks=tracks, series=SERIES.get(name, 'Super Smash Bros.'), notes=notes)
    for i, (enum, title) in enumerate(BGM):
        inv.track(enum, title, file='S1_music.sbk sequence %d' % i, fmt='sequence', stages=stage_tracks.get(enum, []),
                  title_src='decomp src/gm/gmsound.h gmMusicID', notes='BGM id %d (nSYAudioBGM%s)' % (i, enum))
    inv.gap('clip', 'all 47 tracks', SEQ_GAP)
    inv.save()


def main(sources=None):
    sources = sources or ['ssb64']
    if 'ssb64' in sources:
        do_ssb64()


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--sources', default='ssb64')
    main(ap.parse_args().sources.split(','))
