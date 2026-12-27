#!/bin/sh
# emu_match.sh — boot one of the five games in its emulator straight into a VS match, windowed and
# interactive, with the fighters given on the command line. It uses the probes' own match setup in
# their play mode: the match is built as for a trace, then left to your controllers (no trace, no
# scripted inputs). Look at and play the original next to the engine.
#
#   tools/emu_match.sh <ssb64|melee|brawl|sm4sh|ultimate> --p1 FIGHTER [--p2 FIGHTER] [--p3 ..] [--p4 ..]
#       [--stage STAGE] [--costume1 N ..] [--cpu 2,3] [--cpu-level N] [--cpu-idle] [--stock N] [--time M]
#       [--items on|off] [--music on|off] [--mute] [--no-pads] [--headless] [--shot SECONDS [--shot-exit]] [--list] [--engine]
#
#   tools/emu_match.sh melee --p1 fox --p2 marth --cpu 2 --stage battlefield --stock 4
#   tools/emu_match.sh ssb64 --p1 captain_falcon --p2 pikachu --stage hyrule
#   tools/emu_match.sh ultimate --p1 mario --p2 donkey_kong --stage battlefield --time 4
#   tools/emu_match.sh brawl --list
#   tools/emu_match.sh melee --p1 fox --p2 marth --stage battlefield --engine   (the same match in smashengine)
#
# Fighters are data/fighters.toml ids (mario, donkey_kong, captain_falcon, ...) or the game's own
# names; stages the probe's names (--list) or battlefield / final_destination. Ports not given are
# absent; --cpu makes ports CPUs (level --cpu-level, default 9; Melee: --cpu-idle starts them standing
# still, and with --padrouter the router's CPU commands switch them, docs/PLAYTEST.md §2). Items are off
# unless --items on.
#
# Per game (details in probes/TRACE.md "Playing a match"):
#   ssb64     mupen64plus via m64probe --play: the VS battle state written at the first scene switch.
#             Pads: SDL gamepads and the GameCube adapter (SDL's HIDAPI driver), keyboard for P1 if none.
#   melee     Dolphin (DolphinQt) with the dprobe module --play: debug VS mode, StartMeleeRules filled.
#   brawl     Dolphin, dprobe --play: boot redirected to sqVsMelee, the character select skipped.
#             The Wii U GameCube adapter on all four ports (Dolphin's passthrough); with
#             --no-pads standard controllers on Dolphin's default keyboard mapping.
#   sm4sh     Cemu with the probe library (direct=1 play=1): the title's demo battle turned into the
#             VS match. P1 is the GamePad human (GameCube adapter port 1, or the keyboard with
#             --no-pads); other ports are CPUs. Timed match (--time, default 2 minutes).
#   ultimate  Eden + the Skyline plugin (demo route, play flag): two fighters, P1 Eden's player 1
#             (GameCube adapter port 1 through Eden's gcpad engine, or your keyboard bindings with
#             --no-pads) and P2 a CPU. The save's ruleset (2:30 time; --time sets it); --stage works.
#   sm4sh and ultimate don't set costumes, stocks or the CPU level yet (the tool says so).
#
# Keyboards: ssb64 arrows = stick, Shift A, Ctrl B, Z Z, X L, C R, Return Start, I J K L = C buttons
# (input-sdl's own); melee/brawl Dolphin's default GameCube mapping (arrows, X A, Z B, C X, S Y, D Z,
# Q/W L/R, Return); sm4sh arrows = stick, X A, Z B, C X, S Y, Q L, W R (grab), A/E ZL/ZR (shield),
# Return +, T F G H d-pad, I J K L right stick; ultimate your own Eden bindings. Change them in each
# emulator's input dialog: it saves into the private settings below, not your own.
#
# Audio is on unless --mute (dummy/null audio). --no-pads never opens the GameCube adapter (nor any
# pad through SDL's HIDAPI driver): keyboard only. --headless never takes the keyboard focus (implied by
# --shot-exit): Melee and Brawl run without a window, mupen64plus as an SDL background app (SSB64; with
# --shot keep its window: the screenshot needs the video plugin), Cemu and Eden from agent copies of
# themselves (no Dock icon, never activated) launched with open -g (tools/emu_bg.py). --shot S saves a frame about S seconds into the match to /tmp/smashengine/emumatch/<game>_shot.png
# (--shot-exit then quits): the probe's frame dump (Dolphin), the core's screenshot (mupen64plus),
# Eden's shot.req hook, or a capture of Cemu's window.
#
# Emulator settings: a private copy per emulator under the import cache's emu/ folder
# (mupen64plus/, dolphin/, cemu/ = CEMU_CONFIG_DIR, eden-config/ = XDG_CONFIG_HOME); the first run
# of Cemu and Eden starts from a copy of your own settings file. Keys and game data stay where the
# probes use them (Cemu's keys.txt and mlc01, Eden's ~/.local/share/eden); nothing is copied.
exec python3 "$(dirname "$0")/emu_match.py" "$@"
