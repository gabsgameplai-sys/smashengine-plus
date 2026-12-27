#!/usr/bin/env python3
"""make_samples.py — the shipped sample theme in data/themes, and the tests' fixture themes, generated.

data/themes ships "Default" (background = "default", the 10_flame_tunnel preset; nothing else) and one default theme per game
(GAME_THEMES: SSB64, Melee, Brawl, Smash 4, Ultimate, each the game's own backdrop and menu music from the user's files). The five
themes the tests use (Sine Party, Night Drive, Grid Minimal, I'm Blue, Pink Natural; research/ui/party_flow.md) are
generated at build time into the build tree (CMake's test_themes step: <build>/test_themes) or by room_e2e.sh into
its work folder; they never ship. Everything here is synthesised (sine and square tones, envelopes, noise, ffmpeg's own gradient and grid
filters): no third-party media. WAV is written directly; OGG (Vorbis), MP3 and Opus go through ffmpeg (libvorbis or
ffmpeg's own vorbis encoder, libmp3lame, libopus or ffmpeg's own opus encoder), so the formats the theme player reads all have a sample.
Grid Minimal's sample video (grid_clip.mp4, a fixture file for the video tests, not named by its theme.toml) is H.264 + AAC in MP4 (libx264, ffmpeg's aac), with a PNG of its first frame as
its fallback still (FRONTEND §3.14); its Random button art (random_art, FRONTEND §3.13 "Random") is a 2 s
seamless loop drawn by ffmpeg's geq filter (H.264, no sound, under 5 KB) with a JPEG of its first frame as the
fallback still. Run from the repo root:

    python3 tools/themes/make_samples.py [OUT_DIR [THEME...]]             the shipped sample (default data/themes)
    python3 tools/themes/make_samples.py --fixtures OUT_DIR [THEME...]    the tests' five themes

The theme.toml files are written too; rerunning reproduces the same definitions (and so the same theme
ids). The audio bytes may differ between ffmpeg versions, which only changes the files' hashes.
"""
import math
import os
import random
import struct
import subprocess
import sys
import tempfile
import wave

RATE = 22050


def note(n):  # MIDI note -> Hz
    return 440.0 * 2.0 ** ((n - 69) / 12.0)


def tone(freq, dur, shape="sine", vol=0.5, attack=0.01, release=0.08):
    n = int(dur * RATE)
    out = []
    for i in range(n):
        t = i / RATE
        ph = (freq * t) % 1.0
        if shape == "sine":
            v = math.sin(2 * math.pi * ph)
        elif shape == "square":
            v = 1.0 if ph < 0.5 else -1.0
            v *= 0.5
        elif shape == "tri":
            v = 4 * abs(ph - 0.5) - 1
        else:
            v = math.sin(2 * math.pi * ph) + 0.3 * math.sin(4 * math.pi * ph)
        env = min(1.0, t / attack) if attack > 0 else 1.0
        if t > dur - release:
            env *= max(0.0, (dur - t) / release)
        out.append(v * vol * env)
    return out


def mix(dst, src, at):
    i0 = int(at * RATE)
    if len(dst) < i0 + len(src):
        dst.extend([0.0] * (i0 + len(src) - len(dst)))
    for i, v in enumerate(src):
        dst[i0 + i] += v
    return dst


def seq(notes, step, shape, vol, dur=None):
    out = []
    for k, n in enumerate(notes):
        if n is None:
            continue
        mix(out, tone(note(n), dur or step * 0.9, shape, vol), k * step)
    return out


def write_wav(path, samples):
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        peak = max(1e-9, max(abs(s) for s in samples))
        k = 0.9 / peak if peak > 0.9 else 1.0
        w.writeframes(b"".join(struct.pack("<h", int(max(-1, min(1, s * k)) * 32767)) for s in samples))


def encode(samples, path):
    ext = os.path.splitext(path)[1]
    if ext == ".wav":
        write_wav(path, samples)
        return
    with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as tf:
        tmp = tf.name
    write_wav(tmp, samples)
    if ext == ".ogg":
        encs = subprocess.run(["ffmpeg", "-hide_banner", "-encoders"], capture_output=True, text=True).stdout
        # libvorbis when this ffmpeg has it, else its own (experimental, stereo only) encoder
        args = ["-c:a", "libvorbis", "-q:a", "0"] if "libvorbis" in encs else ["-c:a", "vorbis", "-strict", "-2", "-ac", "2", "-b:a", "48k"]
        r = subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", tmp] + args + [path])
    elif ext == ".opus":
        encs = subprocess.run(["ffmpeg", "-hide_banner", "-encoders"], capture_output=True, text=True).stdout
        # libopus when this ffmpeg has it, else its own (experimental) encoder
        args = ["-c:a", "libopus", "-b:a", "32k"] if "libopus" in encs else ["-c:a", "opus", "-strict", "-2", "-b:a", "32k"]
        r = subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", tmp] + args + ["-ar", "48000", "-f", "opus", path])
    else:
        r = subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", tmp, "-c:a", "libmp3lame", "-b:a", "32k", path])
    os.unlink(tmp)
    if r.returncode:
        sys.exit("ffmpeg failed for " + path)


def encode_video(samples, path, seconds=2.5):
    """A synthetic clip: a drifting gradient under a grid, with `samples` as its sound (H.264 + AAC, MP4),
    and its first frame as a PNG next to it (the fallback still)."""
    with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as tf:
        tmp = tf.name
    write_wav(tmp, samples)
    pic = ("gradients=s=320x180:r=30:c0=0x20204a:c1=0xff70c0:c2=0x40e0ff:n=3:speed=0.04:seed=7,"
           "drawgrid=w=32:h=32:t=1:c=white@0.35")
    r = subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi", "-i", pic, "-i", tmp, "-t", str(seconds),
                        "-c:v", "libx264", "-preset", "slow", "-crf", "30", "-pix_fmt", "yuv420p", "-threads", "1",
                        "-c:a", "aac", "-b:a", "64k", "-ar", "48000", "-movflags", "+faststart", "-map_metadata", "-1",
                        "-fflags", "+bitexact", "-flags:v", "+bitexact", "-flags:a", "+bitexact", path])
    os.unlink(tmp)
    if r.returncode:
        sys.exit("ffmpeg failed for " + path)
    still = os.path.splitext(path)[0] + ".png"
    r = subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", path, "-frames:v", "1", "-fflags", "+bitexact", still])
    if r.returncode:
        sys.exit("ffmpeg failed for " + still)


def encode_art(path, seconds=2):
    """A muted, seamlessly looping clip for the Random button: colour waves from ffmpeg's geq filter whose every
    term turns a whole period in `seconds` (so its last frame runs on into its first), H.264 in MP4, 128x72 at
    12 fps; and its first frame as a small JPEG next to it (the fallback still)."""
    w = 2.0 / seconds   # (PI * T * w: one period over the clip)
    pic = ("nullsrc=s=128x72:r=12:d=%s,geq=r='120+100*sin(hypot(X-64,Y-36)/6-PI*T*%g)':g='60+50*sin((X+Y)/15+PI*T*%g)':"
           "b='180+70*sin((X-Y)/13-PI*T*%g)',format=yuv420p" % (seconds, w, w, w))
    r = subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi", "-i", pic, "-an", "-c:v", "libx264", "-preset", "veryslow",
                        "-crf", "34", "-pix_fmt", "yuv420p", "-threads", "1", "-movflags", "+faststart", "-map_metadata", "-1",
                        "-fflags", "+bitexact", "-flags:v", "+bitexact", path])
    if r.returncode:
        sys.exit("ffmpeg failed for " + path)
    still = os.path.splitext(path)[0] + ".jpg"
    r = subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", path, "-frames:v", "1", "-q:v", "6", "-fflags", "+bitexact", still])
    if r.returncode:
        sys.exit("ffmpeg failed for " + still)


def clip_fanfare():
    out = []
    for k, n in enumerate([72, 76, 79, 84]):
        out = mix(out, tone(note(n), 1.6 - 0.25 * k, "tri", 0.3, release=0.6), 0.22 * k)
    return out


def arp_loop(root, chords, bars, shape, bpm=132):
    step = 60.0 / bpm / 2
    notes = []
    for b in range(bars):
        c = chords[b % len(chords)]
        for k in range(8):
            notes.append(root + c[k % len(c)] + (12 if k >= 4 else 0))
    lead = seq(notes, step, shape, 0.22)
    bass = seq([root - 12 + chords[b % len(chords)][0] for b in range(bars) for _ in range(2)], step * 4, "sine", 0.3, step * 3.6)
    return mix(lead, bass, 0.0)


def fanfare(root):
    out = seq([root, root + 4, root + 7, None, root + 12], 0.12, "square", 0.3)
    return mix(out, tone(note(root + 12), 0.9, "tri", 0.35, release=0.5), 0.6)


def wobble():
    out = []
    for i in range(int(1.4 * RATE)):
        t = i / RATE
        f = 330 + 120 * math.sin(2 * math.pi * 6 * t)
        out.append(0.4 * math.sin(2 * math.pi * f * t) * min(1, t / 0.02) * max(0, 1 - t / 1.4))
    return out


def boop():  # a short pitched blip (the sample hit sound)
    out = []
    for i in range(int(0.16 * RATE)):
        t = i / RATE
        f = 880 * (1 - t * 3)
        out.append(0.6 * math.sin(2 * math.pi * f * t) * max(0, 1 - t / 0.16))
    return out


def noise_hit():
    rnd = random.Random(7)
    return [0.5 * (rnd.random() * 2 - 1) * max(0, 1 - i / (0.12 * RATE)) for i in range(int(0.12 * RATE))]


# The shipped sample (data/themes): the default background and nothing else.
SHIPPED = {
    "default": {
        "toml": '''# Default: the shipped theme (tools/themes/make_samples.py): the character select's default background (the
# 10_flame_tunnel preset) and nothing else. Make your own in the content folder (tools/music: the theme editor).
name = "Default"
group = "default"
order = 0                            # first: the fallback a room moves to when it loses its theme's game
background = "default"
''',
        "files": {},
    },
}

# The default themes, one per game (research/ui/ship_plan.md "Default themes"): that game's own menu backdrop as the background
# and its own menu music on the character and stage selects, both read from the user's files at run time (nothing of the game's
# is in the repo; a stage plays its own music, the stage-track popup's default without a theme menu_music). Offered only in a
# room that has the game (requires). Melee's and Brawl's were "Melee Menu" (melee_menu/) and "Brawl Select" (brawl_select/):
# theme.c's kRenamed keeps those names working for a setting or --theme.
def game_theme(name, what, background, track, game, order, alt=None):
    if alt:   # a second menu song, drawn per visit (menu_music + menu_alt: game tracks, with their [[song]] titles)
        (t1, alt_track, t2, artist) = alt
        return {
            "toml": f'''# {name}: {what} behind the home screen and the select screens, and the game's
# menu music (the main menu's and its alternate, drawn per visit) on the character and stage selects, both from your {name} files (tools/themes/make_samples.py). The stages
# play their own music. Offered only in a room that has {name}.
name = "{name}"
group = "default"
order = {order}
background = "{background}"
menu_music = "game:{game}:{track}"     # the main menu's song, or, one visit to the select screen in two, its alternate
menu_alt = "game:{game}:{alt_track}"
menu_alt_chance = 0.5
requires = ["{game}"]

[[song]]
file = "game:{game}:{track}"
title = "{t1}"
artist = "{artist}"

[[song]]
file = "game:{game}:{alt_track}"
title = "{t2}"
artist = "{artist}"
''',
            "files": {},
        }
    return {
        "toml": f'''# {name}: {what} behind the home screen and the select screens, and the game's
# menu music on the character and stage selects, both from your {name} files (tools/themes/make_samples.py). The stages
# play their own music. Offered only in a room that has {name}.
name = "{name}"
group = "default"
order = {order}
background = "{background}"
menu_track = "{game}:{track}"
requires = ["{game}"]
''',
        "files": {},
    }


GAME_THEMES = {
    # the twelve fighters turning in their wait poses over the stone wallpaper of the VS select screens (backdrop_roster_spin.c,
    # backdrop_ssb64_css.c), BattleSelect: the music mnPlayersVSStartScene starts
    # (ref: ssb64 src/mn/mnplayers/mnplayersvs.c syAudioPlayBGM(0, nSYAudioBGMBattleSelect); the stage select keeps it)
    "ssb64": game_theme("SSB64", "SSB64's twelve fighters turning over its character-select wallpaper", "roster_spin:ssb64", "BattleSelect", "ssb64", 1),
    # the main menu's backdrop (backdrop_melee_menu.c), menu01: "Menu" (claim melee.ui.css-music), and menu3, its alternate, every other visit
    "melee": game_theme("Melee", "Melee's own main-menu backdrop", "melee_menu", "menu01", "melee", 2,
                        alt=("Menu", "menu3", "Menu Alternate", "Super Smash Bros. Melee")),
    # the character select's ring of panels (backdrop_brawl_css.c), X02: "Menu 1" (claim brawl.ui.css-music)
    "brawl": game_theme("Brawl", "Brawl's own character-select backdrop", "brawl_css", "X02", "brawl", 3),
    # the flame inside the character select's grid (backdrop_sm4sh_flame.c), CRS01_Menu: "Menu" (claim sm4sh.ui.css-music)
    "sm4sh": game_theme("Smash 4", "Smash 4's own character-select flame", "sm4sh_flame", "CRS01_Menu", "sm4sh", 4),
    # the flame inside the character select's grid (backdrop_ult_flame.c), crs2_01_menu: "Menu" (claim ult.ui.css-music)
    "ultimate": game_theme("Ultimate", "Ultimate's own character-select flame", "ultimate_flame", "crs2_01_menu", "ultimate", 5),
}
SHIPPED.update(GAME_THEMES)

# The trophy rain themes (shipped; research/ui/ship_plan.md "Default themes"): a game's trophies falling slowly behind the
# select screens (engine/frontend/app/backdrop_trophy_rain.c) and that game's trophy music (Melee's lottery, Brawl's and Smash 4's trophy gallery), both read from the user's own
# files of the game at run time; offered only in a room that has the game. Day and night.
def trophy_rain(game, short, title, track, track_title, artist, order, music):
    return {
        "toml": f'''# {title}: {short}'s trophies falling slowly behind the home screen and the select screens, a few at a
# time, lit and turning gently, with {music}; both read from your own {short} files when shown
# (engine/frontend/app/backdrop_trophy_rain.c, app/gamesong.c; tools/themes/make_samples.py). Offered only in a room
# that has {short}; without its files, the default background and no music.
name = "{title}"
group = "default"
order = {order}
background = "trophy_rain:{game}"
menu_music = "game:{game}:{track}"
requires = ["{game}"]

[[song]]
file = "game:{game}:{track}"
title = "{track_title}"
artist = "{artist}"
''',
        "files": {},
    }


SHIPPED.update({
    "trophy_rain_melee": trophy_rain("melee", "Melee", "Melee Trophy Rain", "menu02", "Lottery", "Super Smash Bros. Melee", 6,
                                     "Melee's trophy lottery music"),
    "trophy_rain_brawl": trophy_rain("brawl", "Brawl", "Brawl Trophy Rain", "X19", "Trophy Gallery", "Super Smash Bros. Brawl", 7,
                                     "Brawl's trophy gallery music"),
    "trophy_rain_sm4sh": trophy_rain("sm4sh", "Smash 4", "Smash 4 Trophy Rain", "CRS18_FigureMeikan", "Gallery/Hoard",
                                     "Super Smash Bros. for Wii U", 8, "Smash 4's trophy gallery music"),
})

# The tests' fixture themes (CMake's test_themes step, room_e2e.sh): never shipped.
FIXTURES = {
    "sine_party": {
        "toml": '''# Sine Party: a sample theme (tools/themes/make_samples.py; every sound synthesised).
name = "Sine Party"
background = "rainbow"
menu_music = "menu_loop.ogg"

[[featured]]
stage = "ssb64:dreamland"

[[featured]]
stage = "melee:battlefield"

[[featured]]
stage = "ssb64:sectorz"

[sounds]
hit = "boop.wav"

[[costume]]                                       # pink clothes, as far as each costume part's own alternates go
targets = ["clothing"]
color = "#ff70c0"
mode = "natural"

[[props]]
kind = "sunglasses"
''',
        "files": {
            "menu_loop.ogg": lambda: arp_loop(60, [[0, 4, 7], [-3, 0, 4], [-7, -3, 0], [-5, -1, 2]], 8, "square"),
            "fanfare_up.wav": lambda: fanfare(67),
            "triad_hit.mp3": lambda: mix(tone(note(60), 1.0, "tri", 0.3, release=0.6), mix(tone(note(64), 1.0, "tri", 0.3, release=0.6), tone(note(67), 1.0, "tri", 0.3, release=0.6), 0), 0),
            "wobble.ogg": wobble,
            "boop.wav": boop,
        },
    },
    "night_drive": {
        "toml": '''# Night Drive: a sample theme (tools/themes/make_samples.py; every sound synthesised).
name = "Night Drive"
background = "night"
menu_music = "cruise.mp3"

[[featured]]
stage = "ssb64:castle"

[[featured]]
stage = "melee:finaldest"

[sounds]
voice = "blip.wav"
step = "tick.wav"
''',
        "files": {
            "cruise.mp3": lambda: arp_loop(57, [[0, 3, 7], [-4, 0, 3], [-2, 2, 5]], 6, "sine", bpm=96),
            "drift.ogg": lambda: arp_loop(62, [[0, 5, 9], [-2, 3, 7]], 4, "tri", bpm=88),
            "drift.opus": lambda: arp_loop(62, [[0, 5, 9], [-2, 3, 7]], 4, "tri", bpm=88),   # (the Opus decoder's test file: no theme names it)
            "chime.wav": lambda: mix(tone(note(84), 1.2, "sine", 0.4, release=1.0), tone(note(91), 1.0, "sine", 0.25, release=0.8), 0.15),
            "low_sweep.wav": lambda: [0.45 * math.sin(2 * math.pi * (80 + 300 * i / RATE) * i / RATE) * max(0, 1 - i / (1.2 * RATE)) for i in range(int(1.2 * RATE))],
            "blip.wav": lambda: tone(note(76), 0.09, "square", 0.3, release=0.03),
            "tick.wav": noise_hit,
        },
    },
    "grid_minimal": {
        "toml": '''# Grid Minimal: a sample theme with the Random button's own looping art
# (tools/themes/make_samples.py).
name = "Grid Minimal"
background = "grid"
random_art = "random_waves.mp4"                   # the character select's Random button: looped, muted

[[featured]]
stage = "ssb64:hyrule"

[fallbacks]                                       # where the video can't play: its first frame and the ding
"grid_clip.mp4" = ["grid_clip.png", "ding.wav"]
"random_waves.mp4" = ["random_waves.jpg"]         # (the Random button's art: its first frame)
''',
        "files": {
            "ding.wav": lambda: tone(note(88), 0.6, "sine", 0.4, release=0.5),
            "grid_clip.mp4": clip_fanfare,
            "random_waves.mp4": None,   # (encode_art: a picture only)
        },
    },
    "im_blue": {
        "toml": '''# I'm Blue: a sample theme (tools/themes/make_samples.py; the sound synthesised): everyone's skin and body
# forced blue (FRONTEND §3.18), eyes and logos kept.
name = "I'm Blue"
background = "night"

[[costume]]
targets = ["skin", "body"]                        # "skin" is a creature's body where it has no skin
color = "#2f6bff"
mode = "force"
keep_shading = true
exclude = ["mark.*", "eye.*"]
''',
        "files": {
            "blue_drop.wav": lambda: mix(tone(note(79), 0.35, "sine", 0.35, release=0.25), tone(note(72), 0.6, "sine", 0.35, release=0.5), 0.18),
        },
    },
    "pink_natural": {
        "toml": '''# Pink Natural: a sample theme (tools/themes/make_samples.py): clothes pink, only as far as each part's
# official alternates go (mode natural, FRONTEND §3.18); skin, hair, eyes and logos kept.
name = "Pink Natural"
background = "sunset"

[[costume]]
targets = ["clothing", "armor"]
color = "#ff70c0"
mode = "natural"
''',
        "files": {},
    },
}


# The fixtures' song library (songs.toml at the folder's root, FRONTEND §3.12 "Song metadata") and its night playlist (playlist.toml,
# "Music (2026-12-23)"): every theme of the folder carries the playlist's songs (a match's music at night, the stage-track popup).
# (The songs' `stages` are read and ignored since 2026-12-23: kept as an old library's would be.)
FIXTURE_PLAYLIST = """# The tests' night playlist (tools/themes/make_samples.py --fixtures).
version = 1
night = [
  "dream_arp",
  "pulse_march",
]
"""
FIXTURE_LIBRARY = {
    "toml": '''# The tests' song library (tools/themes/make_samples.py --fixtures; every sound synthesised).
version = 1

[song.dream_arp]
file = "songs/dream_arp.ogg"
title = "Dream Arp"
artist = "make_samples.py"
stages = ["ssb64:dreamland", "ssb64:castle", "ssb64:sectorz", "ssb64:hyrule", "ssb64:jungle", "ssb64:zebes", "ssb64:yoshi", "melee:battlefield"]

[song.pulse_march]
file = "songs/pulse_march.mp3"
title = "Pulse March"
stages = ["melee:battlefield"]
''',
    "files": {
        "dream_arp.ogg": lambda: arp_loop(65, [[0, 4, 7, 11], [2, 5, 9]], 4, "tri", bpm=110),
        "pulse_march.mp3": lambda: arp_loop(55, [[0, 7], [5, 12], [3, 10], [7, 14]], 4, "square", bpm=150),
    },
}


def main():
    args = sys.argv[1:]
    themes = SHIPPED
    if args and args[0] == "--fixtures":
        themes, args = FIXTURES, args[1:]
        if not args:
            sys.exit("usage: make_samples.py --fixtures OUT_DIR [THEME...]")
    out = args[0] if args else os.path.join("data", "themes")
    only = args[1:]
    for name, th in themes.items():
        if only and name not in only:
            continue
        d = os.path.join(out, name)
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, "theme.toml"), "w", newline="\n") as f:
            f.write(th["toml"])
        for fn, gen in th["files"].items():
            if gen is None:
                encode_art(os.path.join(d, fn))
            elif fn.endswith(".mp4"):
                encode_video(gen(), os.path.join(d, fn))
            else:
                encode(gen(), os.path.join(d, fn))
        print(d)
    if themes is FIXTURES and not only:
        os.makedirs(os.path.join(out, "songs"), exist_ok=True)
        with open(os.path.join(out, "songs.toml"), "w", newline="\n") as f:
            f.write(FIXTURE_LIBRARY["toml"])
        with open(os.path.join(out, "playlist.toml"), "w", newline="\n") as f:
            f.write(FIXTURE_PLAYLIST)
        for fn, gen in FIXTURE_LIBRARY["files"].items():
            encode(gen(), os.path.join(out, "songs", fn))
        print(os.path.join(out, "songs.toml"))


if __name__ == "__main__":
    main()
