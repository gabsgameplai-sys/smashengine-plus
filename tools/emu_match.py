#!/usr/bin/env python3
"""emu_match.py: the body of tools/emu_match.sh (usage there and in probes/TRACE.md "Playing a match").

Boots one of the five games in its emulator straight into a VS match through the probes' own
match setup (their play mode: set the match up, then leave it to the controllers), windowed and
interactive. Emulator settings live in a private directory per emulator under CACHE/<emulator>, never
in the user's own; temporary files (the generated match script, logs, screenshots) in TMP.

--padrouter (docs/PLAYTEST.md; tools/dev/smdev.py verify): the pads come from tools/padrouter instead of the
GameCube adapter (the router holds it): Dolphin, Cemu and Eden read the router's DSU server, mupen64plus our
input plugin (tools/padrouter/m64input.c). Those runs keep their settings apart, in CACHE/<emulator>-padrouter,
and never open the adapter.

Melee and Brawl boot fast unless --console-timing: instant disc reads, and the probe runs Dolphin unthrottled and
muted until the match's first tick (docs/PLAYTEST.md §1). Brawl's save is made once, headless, in a settings copy
that has none (brawl_save).
"""
import argparse
import json
import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import time
import tomllib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HOME = os.path.expanduser("~")
EMU = os.path.join(HOME, "emulator_codebases")
STUFF = os.path.expandvars("$SM_GAMEDATA_DIR")   # the game images (engine/core/sm_imagepath.h)
CACHE = os.environ.get("EMU_MATCH_CACHE", os.path.expandvars("$SM_CACHE_DIR/emu"))
TMP = os.environ.get("EMU_MATCH_TMP", "/tmp/smashengine/emumatch")
BUILD = os.path.join(CACHE, "build")
T_START = time.time()   # (the logs say how long the setup before the emulator's launch took)

GAMES = ("ssb64", "melee", "brawl", "sm4sh", "ultimate")
MAX_PORTS = 4


def die(msg):
    sys.exit(f"emu_match: {msg}")


def note(msg):
    print(f"emu_match: {msg}", flush=True)


# ---------------------------------------------------------------------------------------------- names

def read(path):
    with open(path) as f:
        return f.read()


def c_strings(path, array):
    """The string literals of `static const char *const <array>[N] = { ... };` in a C header."""
    m = re.search(re.escape(array) + r"\[\d*\]\s*=\s*\{(.*?)\};", read(path), re.S)
    return re.findall(r'"([^"]*)"', m.group(1)) if m else []


def c_aliases(path, array):
    """{ "name", value } pairs of a brawl_alias table, in order."""
    m = re.search(re.escape(array) + r"\[\]\s*=\s*\{(.*?)\n\};", read(path), re.S)
    return re.findall(r'\{\s*"([^"]+)",\s*(\d+)\s*\}', m.group(1)) if m else []


def rust_match_names(path, fn):
    """The string arms of `pub fn <fn>(id) -> Option<&str> { Some(match id { N => "name", ... }) }`."""
    m = re.search(r"pub fn " + fn + r"\(.*?\{(.*?)\n\}", read(path), re.S)
    return re.findall(r'\d+\s*=>\s*"([^"]+)"', m.group(1)) if m else []


def manifest():
    with open(os.path.join(ROOT, "data/fighters.toml"), "rb") as f:
        return tomllib.load(f)["fighter"]


# Per game: the probe's own name for a fighters.toml kind, where they differ.
PROBE_NAME = {
    "melee": {"popo": "poponana"},
    "brawl": {"popo": "iceclimbers", "poketrainer": "pokezenigame_trainer", "pokezenigame": "pokezenigame_trainer",
              "pokefushigisou": "pokefushigisou_trainer", "pokelizardon": "pokelizardon_trainer"},
}

# Friendly stage names accepted in every game that has the stage, on top of the probe's own names.
STAGE_ALIAS = {
    "ssb64": {"peachs_castle": "castle", "sector_z": "sector", "congo_jungle": "jungle", "planet_zebes": "zebes",
              "yoshis_island": "yoster", "dream_land": "pupupu", "saffron_city": "yamabuki",
              "final_destination": "last"},
    "melee": {"battlefield": "battle", "final_destination": "last", "fountain_of_dreams": "izumi",
              "pokemon_stadium": "pstadium", "yoshis_story": "story", "dream_land": "oldpupupu"},
    "brawl": {"final_destination": "final"},
    "sm4sh": {"final_destination": "end"},
    "ultimate": {"final_destination": "end"},
}
DEFAULT_STAGE = {"ssb64": "pupupu", "melee": "last", "brawl": "final", "sm4sh": "end", "ultimate": "end"}


def _norm(s):
    return re.sub(r"[^a-z0-9]", "", str(s).lower())


def resolve_marks(game, stage):
    """The playtest marks (data/playtest/marks.toml; docs/PLAYTEST.md "place") of `game` on `stage` as the probes' --marks
    argument "x,y,facing;x,y,facing;..." (each port's, in the game's own units), or None when the file has none for it.
    The same rules as engine/frontend/marks.c: [game] is the default, [game.stage] overrides what it sets, [alias.game] maps
    other spellings to a stage name (names compared with case and punctuation ignored)."""
    path = os.path.join(ROOT, "data/playtest/marks.toml")
    if not os.path.exists(path):
        return None
    with open(path, "rb") as f:
        t = tomllib.load(f)
    norm_keys = lambda d: {_norm(k): v for k, v in d.items()}
    g = _norm(game)
    gt = norm_keys(t).get(g)
    if not isinstance(gt, dict):
        return None
    st = _norm(stage or "")
    al = norm_keys(norm_keys(t.get("alias", {})).get(g, {}))
    if st and _norm(al.get(st, "")) != "":
        st = _norm(al[st])
    sub = norm_keys({k: v for k, v in gt.items() if isinstance(v, dict)}).get(st, {}) if st else {}
    def field(k):
        return sub[k] if k in sub else gt.get(k)
    x, y, fc = field("x"), field("y"), field("facing")
    if not isinstance(x, list) or len(x) != 4 or y is None:
        return None
    ys = list(y) if isinstance(y, list) and len(y) == 4 else [float(y if not isinstance(y, list) else y[0])] * 4
    if not (isinstance(fc, list) and len(fc) == 4):
        fc = [-1 if xv > 0 else 1 for xv in x]
    return ";".join(f"{x[i]:g},{ys[i]:g},{-1 if fc[i] < 0 else 1}" for i in range(4))


def stage_names(game):
    """The stage names the game's probe accepts (its own spelling), in its order."""
    if game == "ssb64":
        return ["castle", "sector", "jungle", "zebes", "hyrule", "yoster", "pupupu", "yamabuki", "last"]
    if game == "melee":
        return [s for s in c_strings(os.path.join(ROOT, "probes/dolphin/melee_layout.h"), "kMeleeStageKindNames") if s]
    if game == "brawl":
        return [n for n, _ in c_aliases(os.path.join(ROOT, "probes/dolphin/brawl_layout.h"), "kBrawlStageKinds")]
    if game == "sm4sh":
        return re.findall(r'\{ "([a-z_0-9]+)", [-\d]', read(os.path.join(ROOT, "probes/cemu/sm4sh_menu.c")))
    return rust_match_names(os.path.join(ROOT, "probes/switch/plugin/src/names.rs"), "stage_name")


def fighter_table(game):
    """[(canonical id, display name, the probe's name)] for the game's playable fighters."""
    if game == "melee":
        known = set(c_strings(os.path.join(ROOT, "probes/dolphin/melee_layout.h"), "kMeleeCharacterKindNames"))
    elif game == "brawl":
        known = {n for n, _ in c_aliases(os.path.join(ROOT, "probes/dolphin/brawl_layout.h"), "kBrawlCharacterKinds")}
    elif game == "ultimate":
        known = set(rust_match_names(os.path.join(ROOT, "probes/switch/plugin/src/names.rs"), "kind_name"))
    else:
        known = None   # ssb64: the probe's table is the manifest's; sm4sh: names come from the game at run time
    out = []
    for fid, f in manifest().items():
        g = f.get(game)
        if not g or f.get("playable", True) is False:
            continue
        name = PROBE_NAME.get(game, {}).get(g["kind"], g["kind"])
        if known is not None and name not in known:
            continue
        out.append((fid, f["name"], name))
    return out


def resolve_fighter(game, name):
    table = fighter_table(game)
    for fid, _, probe in table:
        if name in (fid, probe):
            return fid, probe
    die(f"{game} has no fighter '{name}' (tools/emu_match.sh {game} --list)")


def resolve_stage(game, name):
    names = stage_names(game)
    s = STAGE_ALIAS.get(game, {}).get(name, name)
    if s not in names:
        die(f"{game} has no stage '{name}' (tools/emu_match.sh {game} --list)")
    return s


def list_game(game):
    print(f"{game} fighters (id, the game's own name, display name):")
    for fid, disp, probe in fighter_table(game):
        print(f"  {fid:<26} {probe:<24} {disp}")
    print(f"{game} stages (default {DEFAULT_STAGE[game]}):")
    alias = {v: k for k, v in STAGE_ALIAS.get(game, {}).items()}
    print("  " + "  ".join(n + (f" ({alias[n]})" if n in alias else "") for n in stage_names(game)))
    if game == "sm4sh":
        print("  (Smash 4's play route knows these two; other stages need their kinds in probes/cemu/sm4sh_menu.c)")


# ---------------------------------------------------------------------------------------------- helpers

def newer(target, *sources):
    """True when target is missing or older than any source."""
    if not os.path.exists(target):
        return True
    t = os.path.getmtime(target)
    return any(os.path.getmtime(s) > t for s in sources)


def run_quiet(cmd, log, **kw):
    with open(log, "w") as f:
        r = subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT, **kw)
    if r.returncode:
        die(f"{os.path.basename(cmd[0])} failed (see {log})")


def write_script(game, ports, a):
    """The probe's match script (TRACE.md §1 plus the match options)."""
    lines = ["# tools/emu_match.sh " + " ".join(sys.argv[1:]),
             "fighters " + " ".join(p["probe"] if p else "-" for p in ports),
             f"stage {a.stage_resolved}",
             f"items {a.items}"]
    if a.stock:
        lines.append(f"stocks {a.stock}")
    if a.time is not None:
        lines.append(f"time {a.time}")
    for i, p in enumerate(ports):
        if p and p["cpu"]:
            lines.append(f"cpu {i} {a.cpu_level}")
        if p and p.get("human") and game in ("sm4sh", "ultimate"):   # (play mode: the port stays human; probes/switch/NOTES.md, probes/cemu/ADDRESSES.md)
            lines.append(f"human {i}")
        if p and p["costume"] is not None:
            lines.append(f"costume {i} {p['costume']}")
    os.makedirs(TMP, exist_ok=True)
    # (a warm pool runs several at once: each its own script)
    path = os.path.join(TMP, f"{game}_match{'.' + str(os.getpid()) if getattr(a, 'park', False) else ''}.txt")
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")
    return path


def set_ini(text, section, values):
    """Set key = value pairs in one [section] of an ini text (Dolphin/mupen/Eden style), adding what's missing."""
    lines = text.splitlines()
    out, i, found = [], 0, False
    while i < len(lines):
        out.append(lines[i])
        if lines[i].strip() == f"[{section}]":
            found = True
            seen = set()
            i += 1
            while i < len(lines) and not lines[i].startswith("["):
                k = lines[i].split("=", 1)[0].strip()
                if k in values:
                    out.append(f"{k}={values[k]}")
                    seen.add(k)
                else:
                    out.append(lines[i])
                i += 1
            for k, v in values.items():
                if k not in seen:
                    out.append(f"{k}={v}")
            continue
        i += 1
    if not found:
        out.append(f"[{section}]")
        out += [f"{k}={v}" for k, v in values.items()]
    return "\n".join(out) + "\n"


def write_if_changed(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if not os.path.exists(path) or read(path) != text:
        with open(path, "w") as f:
            f.write(text)


def winid_tool():
    exe = os.path.join(BUILD, "emu_winid")
    src = os.path.join(ROOT, "tools/emu_winid.swift")
    if newer(exe, src):
        os.makedirs(BUILD, exist_ok=True)
        run_quiet(["swiftc", "-O", "-o", exe, src], os.path.join(TMP, "emu_winid.build.log"))
    return exe


def window_shot(pid, out):
    """Capture only the emulator's window (screencapture -l), even when it is covered."""
    r = subprocess.run([winid_tool(), str(pid)], capture_output=True, text=True)
    if r.returncode:
        return False
    return subprocess.run(["screencapture", "-x", "-o", "-l", r.stdout.strip(), out]).returncode == 0


# ---------------------------------------------------------------------------------------------- window placement

# --window X,Y,W,H (tools/playtest's layout, docs/PLAYTEST.md §9): the emulator's window frame in screen points (the main
# display's top-left 0,0, title bar included), set through each emulator's own settings in our copies, so no permission
# is needed: Dolphin's render window (Qt.ini renderwidget/geometry; Dolphin.ini [Display] for the no-GUI build), Cemu's
# main window (settings.xml window_position / window_size), Eden's main window (window_state.ini geometry; single-window
# mode), mupen64plus's SDL window (m64probe --window: its video size, then its position at the first frame).
TITLEBAR = 28   # a macOS window's title bar, points (tools/playtest/plan.h PT_TITLEBAR)


def window_rect(text):
    r = [int(v) for v in text.split(",")] if re.fullmatch(r"-?\d+,-?\d+,\d+,\d+", text or "") else []
    if len(r) != 4 or r[2] <= 0 or r[3] <= TITLEBAR:
        raise argparse.ArgumentTypeError(f"--window '{text}': X,Y,W,H (W > 0, H > {TITLEBAR})")
    return r


def qt_geometry(x, y, w, h):
    """QWidget::saveGeometry() of a normal (not maximized, not full-screen) window whose frame is x, y, w, h: format 3.0,
    the frame, the normal and the client rectangles (left, top, right, bottom) below a TITLEBAR, screen 0, and a screen
    width of 0 (Qt skips its check against the current screen's then)."""
    import struct

    def rect(l, t, ww, hh):
        return struct.pack(">iiii", l, t, l + ww - 1, t + hh - 1)
    client = rect(x, y + TITLEBAR, w, h - TITLEBAR)
    return struct.pack(">IHH", 0x1D9D0CB, 3, 0) + rect(x, y, w, h) + client + struct.pack(">iBBi", 0, 0, 0, 0) + client


def qsettings_bytes(b):
    """A QByteArray as QSettings writes it in an ini file: @ByteArray(...), every byte a \\x escape here (unambiguous: an
    escape ends at the next backslash)."""
    return "@ByteArray(" + "".join(f"\\x{c:x}" for c in b) + ")"


def qsettings_unbytes(text):
    """The bytes of an @ByteArray(...) value as QSettings writes it (\\0, \\xHH, \\n ... and plain characters); for tests."""
    m = re.fullmatch(r"@ByteArray\((.*)\)", text.strip())
    if not m:
        return None
    s, out, i = m.group(1), bytearray(), 0
    simple = {"a": 7, "b": 8, "f": 12, "n": 10, "r": 13, "t": 9, "v": 11, "\\": 92, '"': 34, "'": 39, "?": 63, ";": 59, ",": 44, "=": 61}
    while i < len(s):
        if s[i] != "\\":
            out.append(ord(s[i]))
            i += 1
            continue
        c = s[i + 1]
        if c == "x":
            j = i + 2
            while j < len(s) and s[j] in "0123456789abcdefABCDEF":
                j += 1
            out.append(int(s[i + 2:j], 16) & 0xFF)
            i = j
        elif c in "01234567":
            j = i + 1
            while j < len(s) and j < i + 4 and s[j] in "01234567":
                j += 1
            out.append(int(s[i + 1:j], 8))
            i = j
        else:
            out.append(simple.get(c, ord(c)))
            i += 2
    return bytes(out)


def parse_qt_geometry(b):
    """(x, y, w, h) of a saveGeometry() blob's frame, or None (tests and `emu_match.py --show-window`)."""
    import struct
    if not b or len(b) < 24 or struct.unpack(">I", b[:4])[0] != 0x1D9D0CB:
        return None
    l, t, r, btm = struct.unpack(">iiii", b[8:24])
    return l, t, r - l + 1, btm - t + 1


def place_dolphin(user, rect):
    x, y, w, h = rect
    ini = os.path.join(user, "Config/Dolphin.ini")
    text = read(ini) if os.path.exists(ini) else DOLPHIN_INI
    write_if_changed(ini, set_ini(text, "Display", {   # (the no-GUI build's window; the Qt one renders apart from its main window)
        "RenderToMain": "False", "Fullscreen": "False", "RenderWindowAutoSize": "False", "RenderWindowXPos": str(x),
        "RenderWindowYPos": str(y + TITLEBAR), "RenderWindowWidth": str(w), "RenderWindowHeight": str(h - TITLEBAR)}))
    qt = os.path.join(user, "Config/Qt.ini")
    text = read(qt) if os.path.exists(qt) else ""
    write_if_changed(qt, set_ini(text, "renderwidget", {"geometry": qsettings_bytes(qt_geometry(x, y, w, h))}))


def place_cemu(text, rect):
    x, y, w, h = rect
    for tag, a, b in (("window_position", x, y), ("window_size", w, h)):
        block = f"<{tag}>\n        <x>{a}</x>\n        <y>{b}</y>\n    </{tag}>"
        if re.search(rf"<{tag}>.*?</{tag}>", text, re.S):
            text = re.sub(rf"<{tag}>.*?</{tag}>", block, text, count=1, flags=re.S)
        else:
            text = text.replace("</fullscreen>", f"</fullscreen>\n    {block}", 1)
    if "<window_maximized>" in text:
        text = xml_set(text, "window_maximized", "false")
    return text


def place_eden(xdg, text, rect):
    """Eden's main window (window_state.ini [General] geometry, single-window mode: the game renders in it); returns the
    qt-config.ini text with full screen off."""
    ws = os.path.join(xdg, "eden/window_state.ini")
    cur = read(ws) if os.path.exists(ws) else ""
    write_if_changed(ws, set_ini(cur, "General", {"geometry": qsettings_bytes(qt_geometry(*rect))}))
    return set_ini(text, "UI", {"singleWindowMode\\default": "false", "singleWindowMode": "true",
                                "fullscreen\\default": "false", "fullscreen": "false"})


# ---------------------------------------------------------------------------------------------- padrouter

# The GameCube pad on the DSU (DualShock) layout tools/padrouter serves (engine/frontend/padlink.h):
#   A Cross, B Square, X Circle, Y Triangle, Z R1, Start Options, D-pad D-pad, L/R analog L2/R2 (trigger bytes),
#   L/R click L3/R3, L2/R2 digital bits = the click or the analog past 30%, sticks 128 + v (y up = higher).
PADROUTER_DESC = "padrouter"


def padrouter_plugin():
    """mupen64plus-input-padrouter (tools/padrouter/m64input.c) built against the core's API headers."""
    out = os.path.join(BUILD, "mupen64plus-input-padrouter.dylib")
    srcs = [os.path.join(ROOT, f) for f in ("tools/padrouter/m64input.c", "engine/frontend/padlink.c", "engine/frontend/padlink.h",
                                             "engine/frontend/gcpad.h", "engine/session/pad.h")]
    if newer(out, *srcs):
        os.makedirs(BUILD, exist_ok=True)
        inc = os.path.join(EMU, "n64/install/include/mupen64plus")
        run_quiet(["cc", "-O2", "-shared", "-fPIC", "-I", inc, "-I", os.path.join(ROOT, "engine/frontend"),
                   "-I", os.path.join(ROOT, "engine/session"), "-o", out, srcs[0], srcs[1]],
                  os.path.join(TMP, "m64input.build.log"))
    return out


def dolphin_padrouter_ini(dsu_port, ports):
    """Dolphin's DSU client config and the four GameCube pads mapped to the router's DSU pads 0..3."""
    dsu = f"[Server]\nEnabled = True\nEntries = {PADROUTER_DESC}:127.0.0.1:{dsu_port};\n"
    pads = []
    for i in range(MAX_PORTS):
        pads.append(f"""[GCPad{i + 1}]
Device = DSUClient/{i}/{PADROUTER_DESC}
Buttons/A = `Cross`
Buttons/B = `Square`
Buttons/X = `Circle`
Buttons/Y = `Triangle`
Buttons/Z = `R1`
Buttons/Start = `Options`
Main Stick/Up = `Left Y+`
Main Stick/Down = `Left Y-`
Main Stick/Left = `Left X-`
Main Stick/Right = `Left X+`
Main Stick/Dead Zone = 0.0
C-Stick/Up = `Right Y+`
C-Stick/Down = `Right Y-`
C-Stick/Left = `Right X-`
C-Stick/Right = `Right X+`
C-Stick/Dead Zone = 0.0
Triggers/L = `L3`
Triggers/R = `R3`
Triggers/L-Analog = `L2`
Triggers/R-Analog = `R2`
D-Pad/Up = `Pad N`
D-Pad/Down = `Pad S`
D-Pad/Left = `Pad W`
D-Pad/Right = `Pad E`
""")
    return dsu, "\n".join(pads)


# Cemu (src/input/api/DSU/DSUController.cpp): DSU state1 bits are buttons 0..7 (share L3 R3 options up right down
# left), state2 bits 8..15 (L2 R2 L1 R1 triangle circle cross square); triggers are its trigger axis.
DSU_CEMU = dict(L3=1, R3=2, Options=3, Up=4, Right=5, Down=6, Left=7, L2=8, R2=9, L1=10, R1=11, Triangle=12, Circle=13,
                Cross=14, Square=15)
def cemu_dsu_map():
    """The GamePad's VPAD ids to the DSU controller's buttons and axes (AXIS_*/ROT_* as in CEMU_GC), laid out as
    CEMU_GC: Z = ZR (grab), L / R = L / R (shield) from the router's digital L2 / R2 bits (the click or the analog past
    30%, padlink.h: the point our app's Smash 4 shields at, sm4sh_game.c SM4SH_GC_SHIELD_ANALOG)."""
    m = {VPAD_IDS["A"]: DSU_CEMU["Cross"], VPAD_IDS["B"]: DSU_CEMU["Square"], VPAD_IDS["X"]: DSU_CEMU["Circle"],
         VPAD_IDS["Y"]: DSU_CEMU["Triangle"], VPAD_IDS["Left"]: DSU_CEMU["Left"], VPAD_IDS["Right"]: DSU_CEMU["Right"],
         VPAD_IDS["Down"]: DSU_CEMU["Down"], VPAD_IDS["Up"]: DSU_CEMU["Up"], VPAD_IDS["Plus"]: DSU_CEMU["Options"],
         VPAD_IDS["L"]: DSU_CEMU["L2"], VPAD_IDS["R"]: DSU_CEMU["R2"], VPAD_IDS["ZR"]: DSU_CEMU["R1"],
         VPAD_IDS["LUp"]: 39, VPAD_IDS["LDown"]: 45, VPAD_IDS["LLeft"]: 44, VPAD_IDS["LRight"]: 38,
         VPAD_IDS["RUp"]: 41, VPAD_IDS["RDown"]: 47, VPAD_IDS["RLeft"]: 46, VPAD_IDS["RRight"]: 40}
    return m


def cemu_padrouter_profile(dsu_port):
    """The GamePad from the router's DSU pad 0, laid out as emu_match's adapter profile (Smash 4's GamePad defaults:
    Z = ZR grab, L/R = L/R shield, C-stick = right stick), with the GameCube API's own axis ranges so a stick
    reads as it does through the adapter (GameCubeController.cpp: axis 1.20, rotation 1.25, trigger 1.07)."""
    entries = "".join(f"\t\t\t<entry>\n\t\t\t\t<mapping>{k}</mapping>\n\t\t\t\t<button>{v}</button>\n\t\t\t</entry>\n"
                      for k, v in sorted(cemu_dsu_map().items()))
    return (f'<?xml version="1.0" encoding="UTF-8"?>\n<emulated_controller>\n\t<type>Wii U GamePad</type>\n'
            f"\t<toggle_display>0</toggle_display>\n\t<controller>\n\t\t<api>DSUController</api>\n\t\t<uuid>0</uuid>\n"
            f"\t\t<display_name>Controller 1</display_name>\n\t\t<rumble>0</rumble>\n"
            f"\t\t<axis>\n\t\t\t<deadzone>0.25</deadzone>\n\t\t\t<range>1.2</range>\n\t\t</axis>\n"
            f"\t\t<rotation>\n\t\t\t<deadzone>0.25</deadzone>\n\t\t\t<range>1.25</range>\n\t\t</rotation>\n"
            f"\t\t<trigger>\n\t\t\t<deadzone>0.25</deadzone>\n\t\t\t<range>1.07</range>\n\t\t</trigger>\n"
            f"\t\t<ip>127.0.0.1</ip>\n\t\t<port>{dsu_port}</port>\n"
            f"\t\t<mappings>\n{entries}\t\t</mappings>\n\t</controller>\n</emulated_controller>\n")


# Cemu's Wii U Pro Controller mapping ids (src/input/emulated/ProController.h): the GamePad's with Home before the d-pad
PRO_IDS = dict(A=1, B=2, X=3, Y=4, L=5, R=6, ZL=7, ZR=8, Plus=9, Minus=10, Home=11, Up=12, Down=13, Left=14, Right=15,
               LUp=18, LDown=19, LLeft=20, LRight=21, RUp=22, RDown=23, RLeft=24, RRight=25)


def cemu_pro_profile(dsu_port=None, gc_port=None):
    """Player 2 as a Wii U Pro Controller (Cemu's controller1.xml, WPAD channel 0), so Smash 4 sees a second pad: the
    router's DSU pad 1 laid out as player 1's GamePad from DSU pad 0 (cemu_padrouter_profile), GameCube adapter port 2
    laid out as player 1's (CEMU_GC), or neither: the keyboard with no keys, a connected pad that never presses
    anything (--no-pads; a player 2 that stands still)."""
    by_name = {v: k for k, v in VPAD_IDS.items()}
    if dsu_port is not None:
        m, api, uuid, name = cemu_dsu_map(), "DSUController", "1", "Controller 2"
    elif gc_port is not None:
        m, api, uuid, name = CEMU_GC, "GameCube", f"0_{gc_port}", f"Controller {gc_port + 1}"
    else:
        m, api, uuid, name = {}, "Keyboard", "keyboard", "Keyboard"
    entries = "".join(f"\t\t\t<entry>\n\t\t\t\t<mapping>{PRO_IDS[by_name[k]]}</mapping>\n\t\t\t\t<button>{v}</button>\n"
                      f"\t\t\t</entry>\n" for k, v in sorted(m.items(), key=lambda kv: PRO_IDS[by_name[kv[0]]]))
    ranges = ""
    if dsu_port is not None:   # (the same stick ranges as player 1's router profile)
        ranges = (f"\t\t<axis>\n\t\t\t<deadzone>0.25</deadzone>\n\t\t\t<range>1.2</range>\n\t\t</axis>\n"
                  f"\t\t<rotation>\n\t\t\t<deadzone>0.25</deadzone>\n\t\t\t<range>1.25</range>\n\t\t</rotation>\n"
                  f"\t\t<trigger>\n\t\t\t<deadzone>0.25</deadzone>\n\t\t\t<range>1.07</range>\n\t\t</trigger>\n"
                  f"\t\t<ip>127.0.0.1</ip>\n\t\t<port>{dsu_port}</port>\n")
    return (f'<?xml version="1.0" encoding="UTF-8"?>\n<emulated_controller>\n\t<type>Wii U Pro Controller</type>\n'
            f"\t<controller>\n\t\t<api>{api}</api>\n\t\t<uuid>{uuid}</uuid>\n"
            f"\t\t<display_name>{name}</display_name>\n\t\t<rumble>0</rumble>\n{ranges}"
            f"\t\t<mappings>\n{entries}\t\t</mappings>\n\t</controller>\n</emulated_controller>\n")


def eden_padrouter_bindings(dsu_port, pad=0):
    """Player pad+1 (a Pro Controller) from the router's DSU pad `pad` (Eden's cemuhookudp engine, udp_client.cpp), laid out as
    Eden's own GameCube-adapter mapping (gc_adapter.cpp): A B X Y, Start = +, Z = R (grab), L/R = ZL/ZR (shield),
    C-stick = right stick. The engine's triggers are digital: the router's L2/R2 bits (the click or past 30%). The
    sticks' deadzone and range are scaled so a GameCube stick reads as through the adapter (/100 there, /127 here)."""
    g = f"engine:cemuhookudp,guid:0000000000000000000000007f000001,port:{dsu_port},pad:{pad}"
    b = {"a": 0x4000, "b": 0x8000, "x": 0x2000, "y": 0x1000, "plus": 0x0008, "dleft": 0x0080, "dright": 0x0020,
         "ddown": 0x0040, "dup": 0x0010, "r": 0x0800, "zl": 0x0100, "zr": 0x0200}
    out = {f"player_{pad}_button_{k}": f'"{g},button:{v}"' for k, v in b.items()}
    out[f"player_{pad}_button_l"] = '"[empty]"'
    stick = "deadzone:0.118110,range:0.748031"   # (Eden's defaults 0.15 and 0.95, x 100/127)
    out[f"player_{pad}_lstick"] = f'"{g},axis_x:0,axis_y:1,{stick}"'
    out[f"player_{pad}_rstick"] = f'"{g},axis_x:2,axis_y:3,{stick}"'
    return out


# ---------------------------------------------------------------------------------------------- SSB64

N64_GC_SECTION = """; emu_match.sh: the Wii U GameCube adapter as SDL's HIDAPI driver presents it (one joystick per
; port; raw buttons A B X Y, d-pad left right down up, Start, Z, R, L; axes stick x/y, C-stick x/y,
; L/R analog, y up = positive). Smash 64 controls: A, B, Z = R (grab), R analog / L = Z (shield),
; X/Y and the C-stick = C buttons, d-pad up = L (taunt).
[Nintendo GameCube Controller]
plugged = True
mouse = False
AnalogDeadzone = 4096,4096
AnalogPeak = 24000,24000
A Button = button(0)
B Button = button(1)
Z Trig = button(11) axis(5+)
R Trig = button(9)
L Trig = button(7)
Start = button(8)
C Button U = button(2) axis(3+)
C Button D = axis(3-)
C Button L = button(3) axis(2-)
C Button R = axis(2+)
DPad U =
DPad D = button(6)
DPad L = button(4)
DPad R = button(5)
Mempak switch =
Rumblepak switch =
X Axis = axis(0-,0+)
Y Axis = axis(1+,1-)

"""


def ssb64(a, ports, script, env):
    exe = os.path.join(BUILD, "m64probe")
    srcs = [os.path.join(ROOT, "probes/n64", f) for f in ("m64probe.c", "ssb64_probe.c", "probe.h", "ssb64_layout.h")]
    # (the tick lock: the shared client engine/frontend/padlock.c over the router's wire formats padlink.c)
    srcs += [os.path.join(ROOT, "engine/frontend", f) for f in ("padlock.c", "padlink.c", "padlock.h", "padlink.h", "gcpad.h")]
    # (the router subscription: the playtest's speed, pause and step; the place command to come: tools/padrouter/prcpu.c)
    srcs += [os.path.join(ROOT, "tools/padrouter", f) for f in ("prcpu.c", "prcpu.h")]
    inst = os.path.join(EMU, "n64/install")
    if newer(exe, *srcs):
        os.makedirs(BUILD, exist_ok=True)
        run_quiet(["cc", "-O2", "-I", os.path.join(inst, "include/mupen64plus"), "-I", os.path.join(ROOT, "probes/n64"),
                   "-I", os.path.join(ROOT, "engine/frontend"), "-I", os.path.join(ROOT, "engine/session"),
                   "-I", os.path.join(ROOT, "tools/padrouter"), "-o", exe, srcs[0], srcs[1], srcs[4], srcs[5], srcs[9]], os.path.join(TMP, "m64probe.build.log"))
    cfg = os.path.join(CACHE, "mupen64plus-padrouter" if a.padrouter else "mupen64plus")
    for d in ("save", "screenshot"):
        os.makedirs(os.path.join(cfg, d), exist_ok=True)
    if not a.padrouter:
        # input-sdl's auto-config with the adapter added (m64probe --play points SharedDataPath here)
        write_if_changed(os.path.join(cfg, "InputAutoCfg.ini"),
                         N64_GC_SECTION + read(os.path.join(inst, "share/mupen64plus/InputAutoCfg.ini")))
    if a.headless and a.shot:
        die("ssb64: --headless has no video plugin, so no --shot")
    cmd = [exe, "--rom", os.path.join(STUFF, "smash_64.z64"), "--inputs", script, "--play", "--config", cfg]
    if a.headless:
        cmd.append("--headless")
    if a.mute and a.padrouter and not a.headless:   # a playtest: the audio plugin there, muted until the router unmutes it
        cmd.append("--start-muted")                  # (docs/PLAYTEST.md "Sound": its chord + D-pad right, `padrouter sound`)
    elif a.mute:
        cmd.append("--mute")
    if a.headless and os.environ.get("EMU_MATCH_AUDIO"):   # tests: the audio plugin without a window (SDL_AUDIODRIVER=disk)
        cmd.append("--audio")
    if a.music == "off":   # the BGM player's volume forced to 0 (probes/n64/ssb64_probe.c); effects and voices play
        cmd.append("--no-music")
    if os.environ.get("EMU_MATCH_BGM"):   # tests and tools: BGM id N started ten seconds into the match (m64probe --bgm; tools/music/n64seq_cmp.py)
        cmd += ["--bgm", os.environ["EMU_MATCH_BGM"]]
    if a.padrouter:   # the router's pads through our input plugin (mapped as our app maps a GameCube pad for SSB64)
        cmd += ["--input-plugin", padrouter_plugin()]
        env["PADROUTER_PORT"] = str(a.router_port)
        if a.padlog:   # the game's controller 1 as it read it: gSYControllerDevices[0] (hold, tap; stick)
            cmd += ["--watch", "80045228", "--watch", "80045230"]
        cmd += ["--cpu-router", str(a.router_port)]   # the router's speed, pause and step (probes/n64/m64probe.c)
        if a.speedlog:
            cmd.append("--speedlog")
        if not a.no_tick_lock:   # each match tick's pads from the router, written at gcRunAll (probes/n64/ssb64_probe.c)
            cmd += ["--lock-router", str(a.router_port)] + (["--locklog", a.lock_log] if a.lock_log else [])
    if a.window and not a.headless:   # (m64probe: the video size in its config, the position at the first frame)
        cmd += ["--window", ",".join(map(str, a.window))]
    shot = None
    if a.shot:
        cmd += ["--shot", str(int(a.shot * 60))]
        for f in os.listdir(os.path.join(cfg, "screenshot")):
            os.remove(os.path.join(cfg, "screenshot", f))

        def shot(proc):
            d = os.path.join(cfg, "screenshot")
            pngs = [f for f in os.listdir(d) if f.endswith(".png")]
            if not pngs:
                return None
            out = os.path.join(TMP, "ssb64_shot.png")
            shutil.copy(os.path.join(d, pngs[0]), out)
            return out
    return cmd, env, None, shot


# ---------------------------------------------------------------------------------------------- Dolphin

DOLPHIN_INI = """[Core]
SkipIPL = True
EnableCheats = False
SlotA = 255
SlotB = 255
SerialPort1 = 255
GFXBackend = Metal
[Interface]
ConfirmStop = False
UsePanicHandlers = False
[Analytics]
PermissionAsked = True
Enabled = False
[AutoUpdate]
UpdateTrack =
[General]
UseDiscordPresence = False
"""
GFX_INI = """[Settings]
InternalResolution = 2
ShowFPS = False
"""


def dolphin(game, a, ports, script, env):
    mod = os.path.join(BUILD, "libdprobe.so")
    srcs = [os.path.join(ROOT, "probes/dolphin", f) for f in
            ("dprobe.c", "melee_probe.c", "brawl_probe.c", "dprobe.h", "melee_layout.h", "brawl_layout.h")]
    # (the router's CPU commands, Melee: tools/padrouter/prcpu.c over its wire formats, engine/frontend/padlink.c)
    # (the tick lock, Melee and Brawl: probes/dolphin/dlock.c over the shared client engine/frontend/padlock.c)
    srcs[3:3] = [os.path.join(ROOT, f) for f in ("tools/padrouter/prcpu.c", "engine/frontend/padlink.c", "engine/frontend/padlock.c",
                                                 "probes/dolphin/dlock.c")]
    srcs += [os.path.join(ROOT, f) for f in ("tools/padrouter/prcpu.h", "engine/frontend/padlink.h", "engine/frontend/gcpad.h",
                                              "engine/frontend/padlock.h", "probes/dolphin/dlock.h")]
    if newer(mod, *srcs):
        os.makedirs(BUILD, exist_ok=True)
        inc = [x for d in ("tools/padrouter", "engine/frontend", "engine/session") for x in ("-I", os.path.join(ROOT, d))]
        run_quiet(["cc", "-O2", "-fvisibility=hidden", "-shared", "-fPIC"] + inc + ["-o", mod] + srcs[:7],
                  os.path.join(TMP, "dprobe.build.log"))
    user = os.path.join(CACHE, "dolphin-padrouter" if a.padrouter else "dolphin")
    if not os.path.exists(os.path.join(user, "Config/Dolphin.ini")):   # first run only: the user may change them
        write_if_changed(os.path.join(user, "Config/Dolphin.ini"), DOLPHIN_INI)
        write_if_changed(os.path.join(user, "Config/GFX.ini"), GFX_INI)
    if a.padrouter:   # the router's DSU pads (ours, rewritten every run)
        dsu, pads = dolphin_padrouter_ini(a.dsu_port, ports)
        write_if_changed(os.path.join(user, "Config/DSUClient.ini"), dsu)
        write_if_changed(os.path.join(user, "Config/GCPadNew.ini"), pads)
    if a.window:
        place_dolphin(user, a.window)
    probe_args = f"--play --inputs {script}" + (" --padlog" if a.padlog else "")
    if not a.console_timing:   # unthrottled and muted until the match's first tick (dprobe.h set_unthrottled)
        probe_args += " --fast-boot"
    if a.music == "off":   # the game's music volume held at 0 by the probe (melee_probe.c, brawl_probe.c); effects play
        probe_args += " --no-music"
    if a.padrouter and not a.no_tick_lock:   # each match tick's pads from the router (probes/dolphin/dlock.c)
        probe_args += f" --lock-router {a.router_port}" + (f" --locklog {a.lock_log}" if a.lock_log else "")
    if game == "melee":   # the CPUs: idle at the start, and the router's CPU commands (docs/PLAYTEST.md §2)
        probe_args += (" --cpu-idle" if a.cpu_idle else "") + (f" --cpu-router {a.router_port}" if a.padrouter else "")
        probe_args += " --cpulog" if a.cpulog else ""
        probe_args += " --placelog" if a.placelog else ""
        probe_args += " --speedlog" if a.speedlog else ""
        marks = resolve_marks(game, a.stage_resolved)   # the router's place command (docs/PLAYTEST.md): each port's mark
        if marks and a.padrouter:
            probe_args += f" --marks {marks}"   # (no spaces: the probe's arguments are split on them)
    if game == "brawl":   # the router's place command: the probe subscribes in play mode only (docs/PLAYTEST.md)
        probe_args += (f" --cpu-router {a.router_port}" if a.padrouter else "") + (" --placelog" if a.placelog else "") + (" --speedlog" if a.speedlog else "")
        marks = resolve_marks(game, a.stage_resolved)
        if marks and a.padrouter:
            probe_args += f" --marks {marks}"
    shot = None
    frames = os.path.join(TMP, f"{game}_frames")
    if a.shot:
        shutil.rmtree(frames, ignore_errors=True)
        os.makedirs(frames)
        probe_args += f" --frames {int(a.shot * 60)} --frames-out {frames}"

        def shot(proc):
            pngs = sorted(f for f in os.listdir(frames) if f.endswith(".png"))
            if not pngs:
                return None
            out = os.path.join(TMP, f"{game}_shot.png")
            shutil.copy(os.path.join(frames, pngs[0]), out)
            return out
    env.update(DOLPHIN_PROBE=mod, DOLPHIN_PROBE_ARGS=probe_args)
    # Pads: the Wii U GameCube adapter on all four ports (Dolphin's passthrough), or standard
    # controllers for the human ports (Dolphin's default keyboard mapping; set others up in its
    # Controllers dialog, saved in this user dir).
    over = []
    for i in range(MAX_PORTS):
        if a.headless or a.no_pads or a.padrouter:   # (padrouter: a standard controller, read from DSU pad i)
            dev = 6 if ports[i] and not ports[i]["cpu"] else 0
        else:
            dev = 12
        over.append(f"Dolphin.Core.SIDevice{i}={dev}")
        over.append(f"Dolphin.Core.AdapterRumble{i}=False")   # (no rumble through the adapter)
    if a.padrouter:   # the router's pads drive the game while the engine's window has the focus (smdev verify)
        over.append("Dolphin.Input.BackgroundInput=True")
    for i in range(1, 5):
        over.append(f"Wiimote.Wiimote{i}.Source=0")   # no emulated Wii remotes (Brawl takes GameCube pads; "Wiimote" is
        # the -C name of Config::System::WiiPad: with "WiiPad" Wii Remote 1 stayed emulated, its Home on the Return key)
    over.append("Dolphin.DSP.Backend=" + ("No Audio Output" if a.mute else "Cubeb"))
    if os.environ.get("EMU_MATCH_AUDIO") and a.mute:   # tests: the DSP's mixed output to <user>/Dump/Audio (nothing audible)
        over += ["Dolphin.DSP.DumpAudio=True", "Dolphin.DSP.DumpAudioSilent=True"]
    # the disc: instant reads (loads), or the console's timing (--console-timing). Not in Dolphin.ini: per run.
    over.append(f"Dolphin.Core.FastDiscSpeed={not a.console_timing}")
    iso = os.path.join(STUFF, "melee_usa.iso" if game == "melee" else "brawl_rev2.iso")
    boot = iso
    if game == "brawl":
        brawl_save(user, mod, script, over)
    if a.headless:
        cmd = [os.path.join(EMU, "dolphin/build/Binaries/dolphin-emu-nogui"), "-p", "headless", "-u", user,
               "-v", "Metal", "-e", boot]
    else:
        cmd = [os.path.join(EMU, "dolphin/build/Binaries/DolphinQt.app/Contents/MacOS/DolphinQt"), "-u", user, "-b",
               "-e", boot]
    for o in over:
        cmd += ["-C", o]
    return cmd, env, None, shot


BRAWL_SAVE = "Wii/title/00010000/52534245/data"   # (the game's NAND save: RSBE's title data)


def brawl_save(user, mod, script, over):
    """Brawl's save in the user dir's NAND, made once by the game itself: without one the game asks to create it at
    boot (the probe answers, but the prompt shows for seconds in the window). Made by a headless no-GUI boot (no pads,
    no sound, unthrottled) that stops once the probe has sent the boot on to the match, so the save is there before
    any window opens. It stays in the user dir (CACHE) by default; it may be committed in the repo."""
    data = os.path.join(user, BRAWL_SAVE)
    if os.path.isdir(data) and any(f.startswith("advsv") for f in os.listdir(data)):
        return
    note("brawl: no save in this Dolphin user dir yet: the game makes one (headless, once)")
    log = os.path.join(TMP, "brawl_save.log")
    cmd = [os.path.join(EMU, "dolphin/build/Binaries/dolphin-emu-nogui"), "-p", "headless", "-u", user, "-v", "Null",
           "-e", os.path.join(STUFF, "brawl_rev2.iso")]
    keep = [o for o in over if not o.startswith(("Dolphin.Core.SIDevice", "Dolphin.DSP.Backend"))]
    keep += [f"Dolphin.Core.SIDevice{i}=0" for i in range(1, MAX_PORTS)] + [
        "Dolphin.Core.SIDevice0=6", "Dolphin.DSP.Backend=No Audio Output", "DualShockUDPClient.Server.Enabled=False"]
    for o in keep:
        cmd += ["-C", o]
    env = dict(os.environ, DOLPHIN_PROBE=mod, DOLPHIN_PROBE_ARGS=f"--play --inputs {script} --fast-boot",
               SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0")
    done = re.compile(r"brawl: next sequence sqVsMelee|brawl: the game starts sqVsMelee")
    with open(log, "w") as lf:
        proc = subprocess.Popen(cmd, env=env, stdout=lf, stderr=subprocess.STDOUT, start_new_session=True)
    try:
        deadline = time.time() + 180
        while time.time() < deadline and proc.poll() is None and not done.search(read(log)):
            time.sleep(0.2)
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(20)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
    ok = os.path.isdir(data) and any(f.startswith("advsv") for f in os.listdir(data))
    note("brawl: save made" if ok else f"brawl: no save made (log {log}); the game will ask at boot")


# ---------------------------------------------------------------------------------------------- Cemu

# Cemu mapping ids (src/input/api/Controller.h Buttons2, src/input/emulated/VPADController.h ButtonId).
VPAD = dict(A=1, B=2, X=3, Y=4, L=5, R=6, ZL=7, ZR=8, Plus=9, Minus=10, Up=11, Down=12, Left=13, Right=14,
            LUp=17, LDown=18, LLeft=19, LRight=20, RUp=21, RDown=22, RLeft=23, RRight=24)
AXIS_XP, AXIS_YP, ROT_XP, ROT_YP, TRIG_XP, TRIG_YP, AXIS_XN, AXIS_YN, ROT_XN, ROT_YN = 38, 39, 40, 41, 42, 43, 44, 45, 46, 47
VPAD_IDS = VPAD
# A GameCube pad on the adapter (GameCubeController.cpp: buttons A B X Y, d-pad left right down up,
# Start, Z, R, L; y up = positive) as the GamePad, laid out for Smash 4's GamePad defaults: Z = ZR (grab),
# L/R analog = L/R (shield), C-stick = right stick (smash attacks). The game's GamePad defaults (probes/cemu/ADDRESSES.md
# "Input source", found by pressing each button): L/R guard (0x8), ZL/ZR guard|catch (0x18, the grab), as the GameCube
# pad's L/R and Z are in the game and in our app (sm4sh_game.c input_from_pad). Until 2026-12-28 L/R went to ZL/ZR and Z
# to R, so the triggers grabbed and Z shielded.
CEMU_GC = {VPAD["A"]: 0, VPAD["B"]: 1, VPAD["X"]: 2, VPAD["Y"]: 3, VPAD["Left"]: 4, VPAD["Right"]: 5,
           VPAD["Down"]: 6, VPAD["Up"]: 7, VPAD["Plus"]: 8, VPAD["ZR"]: 9, VPAD["L"]: TRIG_XP, VPAD["R"]: TRIG_YP,
           VPAD["LUp"]: AXIS_YP, VPAD["LDown"]: AXIS_YN, VPAD["LLeft"]: AXIS_XN, VPAD["LRight"]: AXIS_XP,
           VPAD["RUp"]: ROT_YP, VPAD["RDown"]: ROT_YN, VPAD["RLeft"]: ROT_XN, VPAD["RRight"]: ROT_XP}
# The keyboard (macOS virtual key codes): arrows = stick, X A / Z B / C X / S Y, Q L / W R (shield),
# A ZL / E ZR (grab), Return +, T F G H d-pad, I J K L right stick.
CEMU_KEYS = {VPAD["A"]: 7, VPAD["B"]: 6, VPAD["X"]: 8, VPAD["Y"]: 1, VPAD["L"]: 12, VPAD["R"]: 13, VPAD["ZL"]: 0,
             VPAD["ZR"]: 14, VPAD["Plus"]: 36, VPAD["Up"]: 17, VPAD["Left"]: 3, VPAD["Down"]: 5, VPAD["Right"]: 4,
             VPAD["LUp"]: 126, VPAD["LDown"]: 125, VPAD["LLeft"]: 123, VPAD["LRight"]: 124,
             VPAD["RUp"]: 34, VPAD["RDown"]: 40, VPAD["RLeft"]: 38, VPAD["RRight"]: 37}


def cemu_profile(gc):
    api, uuid, name, m = ("GameCube", "0_0", "Controller 1", CEMU_GC) if gc else ("Keyboard", "keyboard", "Keyboard", CEMU_KEYS)
    entries = "".join(f"\t\t\t<entry>\n\t\t\t\t<mapping>{k}</mapping>\n\t\t\t\t<button>{v}</button>\n\t\t\t</entry>\n"
                      for k, v in sorted(m.items()))
    return (f'<?xml version="1.0" encoding="UTF-8"?>\n<emulated_controller>\n\t<type>Wii U GamePad</type>\n'
            f"\t<toggle_display>0</toggle_display>\n\t<controller>\n\t\t<api>{api}</api>\n\t\t<uuid>{uuid}</uuid>\n"
            f"\t\t<display_name>{name}</display_name>\n\t\t<rumble>0</rumble>\n\t\t<mappings>\n{entries}"
            f"\t\t</mappings>\n\t</controller>\n</emulated_controller>\n")


def relay_probe_lines(log, prefix, proc):
    """Print the emulator log's lines that start with `prefix` (our probe's own lines; the emulator's other output may hold key
    material and stays in the log) as they appear, until the emulator ends."""
    pos = 0
    while proc.poll() is None:
        try:
            with open(log, errors="replace") as f:
                f.seek(pos)
                text = f.read()
                pos = f.tell()
        except OSError:
            text = ""
        for line in text.splitlines():
            if line.startswith(prefix):
                note("sm4sh: " + line[len(prefix):])
        time.sleep(0.5)


def cemu_profile_before_1228():
    """The adapter profile cemu_profile(True) wrote before 2026-12-28 (L/R to ZL/ZR, Z to R: the triggers grabbed), so a
    session replaces it with today's while a profile changed in Cemu's input dialog stays."""
    m = dict(CEMU_GC)
    del m[VPAD["L"]], m[VPAD["R"]], m[VPAD["ZR"]]
    m.update({VPAD["R"]: 9, VPAD["ZL"]: TRIG_XP, VPAD["ZR"]: TRIG_YP})
    entries = "".join(f"\t\t\t<entry>\n\t\t\t\t<mapping>{k}</mapping>\n\t\t\t\t<button>{v}</button>\n\t\t\t</entry>\n"
                      for k, v in sorted(m.items()))
    return (f'<?xml version="1.0" encoding="UTF-8"?>\n<emulated_controller>\n\t<type>Wii U GamePad</type>\n'
            f"\t<toggle_display>0</toggle_display>\n\t<controller>\n\t\t<api>GameCube</api>\n\t\t<uuid>0_0</uuid>\n"
            f"\t\t<display_name>Controller 1</display_name>\n\t\t<rumble>0</rumble>\n\t\t<mappings>\n{entries}"
            f"\t\t</mappings>\n\t</controller>\n</emulated_controller>\n")


def xml_set(text, tag, value):
    return re.sub(rf"<{tag}>[^<]*</{tag}>", f"<{tag}>{value}</{tag}>", text, count=1)


def sm4sh(a, ports, script, env):
    lib_dir = os.path.join(BUILD, "cemu")
    lib = os.path.join(lib_dir, "sm4sh_probe.dylib")
    srcs = [os.path.join(ROOT, "probes/cemu", f) for f in os.listdir(os.path.join(ROOT, "probes/cemu"))
            if f.endswith((".c", ".h"))]
    import fcntl
    os.makedirs(TMP, exist_ok=True)
    with open(os.path.join(TMP, "cemu_probe.build.lock"), "w") as lk:   # (a warm pool's runs may start together)
        fcntl.flock(lk, fcntl.LOCK_EX)
        if newer(lib, *srcs):
            run_quiet([os.path.join(ROOT, "probes/cemu/build.sh"), lib_dir], os.path.join(TMP, "cemu_probe.build.log"))
    cfg = os.path.join(CACHE, "cemu-padrouter" if a.padrouter else "cemu")
    user_settings = os.path.join(HOME, "Library/Application Support/Cemu/settings.xml")
    exe = os.path.join(EMU, "cemu/bin/Cemu_release")
    sp = None
    if a.park:
        # the playtest's warm pool (docs/PLAYTEST.md "Warm pool"): a pool slot of its own (settings, user and cache folders, a
        # bundle with its own Metal cache; tools/emu_bg.py), taken with at most 20 s of waiting; its settings are the session's
        # (a fresh copy of the play settings below), its window invisible and inert and its sound muted until the go
        import atexit
        import emu_bg
        if not emu_bg.cemu_has_pool(exe):
            die("warm pool: this Cemu has no CEMU_USER_DIR / CEMU_MUTE_REQ / CEMU_PROBE_WINDOW_REQ: rebuild it from its probes "
                "branch (probes/emulators/cemu.patch)")
        ok, free = emu_bg.cemu_pool_disk_ok()
        if not ok:
            die(f"warm pool: {free:.0f} GB free on the slots' volume, under the {emu_bg.POOL_MIN_FREE_GB} GB stop line")
        want = [int(x) for x in a.pool_slots.split(",") if x.strip()] if a.pool_slots else emu_bg.cemu_pool_slots()
        slot = emu_bg.cemu_slot_acquire(want, wait=20, note="emu_match sm4sh --park " + script)
        if slot is None:
            die(f"warm pool: no Cemu pool slot free ({', '.join(map(str, want))}; locks /tmp/smashengine/cemu.pool<n>.lock.d)")
        atexit.register(emu_bg.cemu_slot_release, slot)
        sp = emu_bg.cemu_slot_prepare(slot)
        a.cemu_slot, a.pool_slot = slot, slot
        a.pool_bundle = emu_bg.cemu_pool_slot_bundle(slot)
        seeded = emu_bg.cemu_pool_seed_shaders(slot)
        if seeded:
            note(f"warm pool: the shader caches seeded from the shared ones ({', '.join(seeded)})")
        base = os.path.join(cfg, "settings.xml")
        if not os.path.exists(base):
            base = os.path.join(CACHE, "cemu", "settings.xml")
        cfg = sp["config"]
        shutil.copy(base if os.path.exists(base) else user_settings, os.path.join(cfg, "settings.xml"))
        note(f"sm4sh: Cemu pool slot {slot} ({sp['root']})")
    settings = os.path.join(cfg, "settings.xml")
    if not os.path.exists(settings):   # first run: start from the user's settings (graphics, game paths), never keys.txt
        os.makedirs(cfg, exist_ok=True)
        plain = os.path.join(CACHE, "cemu", "settings.xml")
        shutil.copy(plain if a.padrouter and os.path.exists(plain) else user_settings, settings)
    text = read(settings)
    # (a playtest's Cemu with the probes build's live mute is at the user's volume and muted through CEMU_MUTE_REQ, so the
    # router can unmute it; a headless run's, or one without the live mute, at volume 0)
    live_mute = a.padrouter and not a.headless and emu_bg_has_pool(exe)
    vol = "0" if a.mute and not live_mute else "50"
    text = xml_set(xml_set(text, "TVVolume", vol), "PadVolume", "0")
    text = xml_set(text, "fullscreen", "false")
    if a.park:
        text = xml_set(xml_set(text, "mlc_path", ""), "play_boot_sound", "false")   # (the slot's own mlc01; never a sound at boot)
    if a.window:   # (the game draws in the main window; the GamePad's own window stays shut)
        text = xml_set(place_cemu(text, a.window), "open_pad", "false")
    write_if_changed(settings, text)
    # the GamePad profile: ours on the first run and when switching between the adapter and the keyboard;
    # otherwise kept, so mappings changed in Cemu's input dialog stay
    prof = os.path.join(cfg, "controllerProfiles/controller0.xml")
    want_api = "Keyboard" if a.no_pads else "GameCube"
    if a.padrouter:   # the router's DSU pad 0 (ours, rewritten every run)
        write_if_changed(prof, cemu_padrouter_profile(a.dsu_port))
    elif not os.path.exists(prof) or f"<api>{want_api}</api>" not in read(prof) or read(prof) == cemu_profile_before_1228():
        write_if_changed(prof, cemu_profile(not a.no_pads))   # (our own adapter profile from before the shield fix is replaced)
    # player 2: Smash 4 makes a port human only when its controller is connected, so --human 2 connects a Pro Controller
    # (the router's DSU pad 1, the adapter's port 2, or with --no-pads a keyless one) and the probe makes the port's
    # record human; otherwise no controller1.xml, and the play route's player 2 is a CPU
    prof2 = os.path.join(cfg, "controllerProfiles/controller1.xml")
    if ports[1] and ports[1]["human"]:
        write_if_changed(prof2, cemu_pro_profile(dsu_port=a.dsu_port) if a.padrouter else
                         cemu_pro_profile() if a.no_pads else cemu_pro_profile(gc_port=1))
    elif os.path.exists(prof2):
        os.remove(prof2)
    # EMU_MATCH_CEMU_ARGS: extra probe args (research, e.g. dev=7777 for probes/cemu/dev.py)
    extra = os.environ.get("EMU_MATCH_CEMU_ARGS", "")
    if a.padlog:
        extra += " padlog=1"
    if a.park:
        extra += f" park={sp['probe']}"
    # the router's place command (docs/PLAYTEST.md "place", §15): the marks for the probe (place_frame in sm4sh_probe.c) and the
    # router subscription that hands it the router's count through a file (PlaceBridge, as for Ultimate's plugin); play mode with
    # the router only, so traces never see either. A parked Cemu subscribes at its go (the router of the session that takes it).
    marks = resolve_marks("sm4sh", a.stage_resolved)
    if marks and a.padrouter:
        seq = os.path.join(sp["probe"] if a.park else TMP, "place.seq")
        if os.path.exists(seq):
            os.remove(seq)
        extra += f" marks={marks} placeseq={seq}" + (" placelog=1" if a.placelog else "")
        start_bridge = lambda: PlaceBridge(a.router_port, seq)
        if a.park:
            a.park_bridge = start_bridge
        else:
            start_bridge()
        note(f"sm4sh: place marks {marks} (router port {a.router_port})")
    env.update(CEMU_PROBE=lib, CEMU_PROBE_ARGS=f"script={script} direct=1 play=1 {extra}".strip(), CEMU_CONFIG_DIR=cfg)
    if a.no_pads or a.padrouter:
        env["CEMU_NO_GC_ADAPTER"] = "1"
    if a.headless or a.shot_exit:   # (scripted runs, tests: the window at opacity 0, never focused; no SDL HID init: probes/cemu/ADDRESSES.md)
        env.update(CEMU_PROBE_PARK_WINDOW="1", SMASH_NO_HID="1")
    cwd = os.path.join(cfg, "cwd")   # Cemu may write files (a keys.txt template) into its cwd
    if a.park:
        # (the probes build: its own user and cache folders; the live mute, booted muted (the go unmutes it); the window at
        # opacity 0, never activated, until window.req says "show" (the go); SMASH_NO_HID: no SDL joystick init to hang on)
        a.park_dirs = (sp["probe"], sp["probe"])
        a.park_window = not a.headless   # (a headless run's window is never shown: tests)
        mute_req = os.path.join(sp["probe"], "mute.req")
        with open(mute_req, "w") as f:
            f.write("1\n")
        env.update(CEMU_USER_DIR=sp["user"], CEMU_CACHE_DIR=sp["cache"], CEMU_MUTE_REQ=mute_req, CEMU_PROBE_PARK_WINDOW="1",
                   CEMU_PROBE_WINDOW_REQ=os.path.join(sp["probe"], "window.req"), CEMU_GPU_IDLE_NAP="1", CEMU_DSU_KEEPALIVE="1",
                   SMASH_NO_HID="1")
        if a.headless:   # (tests: no audio device opened at all, the mix to a scratch file removed at the end)
            wav = os.path.join(sp["probe"], "audio.wav")
            env["CEMU_AUDIO_WAV"] = wav
            atexit.register(lambda: os.path.exists(wav) and os.remove(wav))
        cwd = sp["cwd"]
    elif live_mute:
        # the live mute (docs/PLAYTEST.md "Sound"): the router writes mute.req in the play settings' folder
        mute_req = os.path.join(cfg, "mute.req")
        with open(mute_req, "w") as f:
            f.write("1\n" if a.mute else "0\n")
        env["CEMU_MUTE_REQ"] = mute_req
    os.makedirs(cwd, exist_ok=True)
    cmd = [exe, "-g", os.path.join(STUFF, "smash_wiiu_dlc.wua")]

    def shot(proc):
        out = os.path.join(TMP, "sm4sh_shot.png")
        return out if window_shot(proc.pid, out) else None
    log = os.path.join(TMP, "sm4sh.log")
    shot.ready = (lambda: os.path.exists(log) and "direct: starting the match" in read(log), 12)
    return cmd, env, cwd, shot if a.shot else None


def emu_bg_has_pool(exe):
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import emu_bg
    return emu_bg.cemu_has_pool(exe)


# ---------------------------------------------------------------------------------------------- Eden

TITLE = "01006A800016E000"
EDEN_DATA = os.path.join(HOME, ".local/share/eden")
SD = os.path.join(EDEN_DATA, "sdmc")
PROBE_DIR = os.path.join(SD, "smashprobe")
RUN_DIR = os.path.join(PROBE_DIR, "run")
PLUGIN_DIR = os.path.join(SD, "atmosphere/contents", TITLE, "romfs/skyline/plugins")
EXEFS_MOD = os.path.join(EDEN_DATA, "load", TITLE, "skyline/exefs")
SWITCH_BUILD = os.path.join(EMU, "probe-build/switch")


def eden_gc_bindings():
    """Eden's own GameCube-adapter mapping (gc_adapter.cpp GetButtonMappingForDevice) for player 1."""
    g = "engine:gcpad,port:0"
    b = {"a": 0x100, "b": 0x200, "x": 0x400, "y": 0x800, "plus": 0x1000, "dleft": 0x1, "dright": 0x2, "ddown": 0x4,
         "dup": 0x8, "r": 0x10}
    out = {f"player_0_button_{k}": f'"{g},button:{v}"' for k, v in b.items()}
    out["player_0_button_zl"] = f'"{g},button:64,axis:4,threshold:0.500000,range:1.900000,direction:+"'
    out["player_0_button_zr"] = f'"{g},button:32,axis:5,threshold:0.500000,range:1.900000,direction:+"'
    out["player_0_lstick"] = f'"{g},axis_x:0,axis_y:1"'
    out["player_0_rstick"] = f'"{g},axis_x:2,axis_y:3"'
    return out


class PlaceBridge:
    """The Ultimate probe's router subscription (docs/PLAYTEST.md "place"; probes/switch/plugin/src/place.rs). The Skyline
    plugin runs inside the game and has no socket to the router, so this side subscribes for it, as the Dolphin probes do
    themselves (tools/padrouter/prcpu.c): a PL_ROLE_EMU_CPU client of the router's stream (engine/frontend/padlink.h: a
    hello "SMPC" every 0.5 s; place_seq in the high nibbles of the first two ports' CPU-op bytes of each "SMPR"), which
    counts the place commands it hears after subscribing (the one already there is older than the session, as prcpu.c
    skips it) and writes the count to PROBE_DIR/place.seq (decimal, a temporary file renamed over it). The plugin reads
    that file once a game frame in play mode and places every fighter when the count grew. A daemon thread: it ends with
    emu_match."""

    def __init__(self, router_port, path):
        import socket
        import threading
        self.path, self.count, self.last, self.have = path, 0, 0, False
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.connect(("127.0.0.1", router_port))
        self.sock.settimeout(0.1)
        self.hello = b"SMPC" + bytes([1, 2, 0, 0]) + struct.pack("<I", (os.getpid() ^ 0xC0DE) & 0xFFFFFFFF)   # role emu_cpu, cmd hello, no CPUs
        threading.Thread(target=self.run, daemon=True).start()

    def write(self):
        tmp = self.path + ".tmp"
        with open(tmp, "w") as f:
            f.write(f"{self.count}\n")
        os.replace(tmp, self.path)

    def run(self):
        next_hello = 0.0
        while True:
            now = time.monotonic()
            if now >= next_hello:
                try:
                    self.sock.send(self.hello)
                except OSError:   # (no router yet: refused)
                    pass
                next_hello = now + 0.5
            try:
                b = self.sock.recv(256)
            except OSError:   # (timeout, or refused)
                continue
            if len(b) != 64 or b[:4] != b"SMPR" or b[4] != 1:
                continue
            seq = (b[24 + 9] >> 4) | (b[34 + 9] >> 4) << 4
            if self.have and seq != self.last:
                self.count += (seq - self.last) & 0xFF
                try:
                    self.write()
                except OSError as e:
                    note(f"place: cannot write {self.path}: {e}")
                note(f"place: router command (count {self.count}) -> the probe")
            self.last, self.have = seq, True


def ultimate(a, ports, script, env):
    import atexit
    import emu_bg
    global SD, PROBE_DIR, RUN_DIR, PLUGIN_DIR, EXEFS_MOD
    slot = None
    cmd_exe = os.path.join(EMU, "eden/build/bin/eden.app/Contents/MacOS/eden")
    # --headless without --shot: the Qt app on Qt's offscreen platform in its slot (no window can exist, as
    # probes/switch/run_probe.py --headless runs; the tests' play sessions); a --shot needs the renderer and stays the
    # background agent copy
    a.eden_offscreen = bool(a.headless and not a.shot)
    if a.park:
        # the playtest's warm pool (docs/PLAYTEST.md "Warm pool"): a slot of the pool's own (above the agents' trace slots),
        # taken with at most 20 s of waiting, windowed (the slot's agent copy with the window park) or, --headless, offscreen
        ok, free = emu_bg.eden_pool_disk_ok()
        if not ok:
            die(f"warm pool: {free:.0f} GB free on the slots' volume, under the {emu_bg.POOL_MIN_FREE_GB} GB stop line")
        want = [int(x) for x in a.pool_slots.split(",") if x.strip()] if a.pool_slots else emu_bg.eden_pool_slots()
        t_slot = time.time()   # (a few seconds' wait: the slot of a pooled Eden being stopped comes free in one or two)
        while slot is None and time.time() - t_slot < 20:
            for n in want:
                slot = emu_bg.eden_slot_acquire(n, wait=0, note="emu_match ultimate --park " + script)
                if slot is not None:
                    break
            else:
                time.sleep(0.5)
        if slot is None:
            die(f"warm pool: no pool slot free ({', '.join(map(str, want))}; tools/ult/edenwait --slots)")
        atexit.register(emu_bg.eden_slot_release, slot)
        sp = emu_bg.eden_slot_prepare(slot)
        SD, PROBE_DIR = sp["sd"], sp["probe"]
        RUN_DIR = os.path.join(PROBE_DIR, "run")
        PLUGIN_DIR = os.path.join(SD, "atmosphere/contents", TITLE, "romfs/skyline/plugins")
        EXEFS_MOD = os.path.join(sp["load"], TITLE, "skyline/exefs")
        a.eden_slot = slot
        bundle, why = emu_bg.eden_pool_bundle()
        if bundle:   # (offscreen too when there is one: the same binary as a windowed pool's, run directly)
            cmd_exe = os.path.join(bundle, "Contents/MacOS/eden")
        if not a.eden_offscreen:
            if not bundle:
                die("warm pool: " + why)
            if why:
                note("warm pool: " + why)
            # (the slot's own copy: its own Metal compiler cache, warm from the slot's second boot on; emu_bg.eden_pool_slot_bundle)
            a.pool_bundle = emu_bg.eden_pool_slot_bundle(slot, bundle)
            seeded = emu_bg.eden_pool_seed_shaders(slot)
            if seeded:
                note(f"warm pool: the pipeline cache seeded from the shared one ({', '.join(seeded)})")
        note(f"ultimate: Eden pool slot {slot} ({sp['eden']}){' offscreen' if a.eden_offscreen else ''}")
    elif a.headless or a.shot_exit:
        # a scripted background run: an isolated Eden slot (its own NAND clone, SD card and probe folder; tools/emu_bg.py,
        # probes/switch/NOTES.md "Slots"), so it runs beside the owner's Eden and other agents' runs
        slot = emu_bg.eden_slot_acquire(wait=1800, note="emu_match ultimate " + script)
        if slot is None:
            die("no Eden slot came free")
        atexit.register(emu_bg.eden_slot_release, slot)
        sp = emu_bg.eden_slot_prepare(slot)
        SD, PROBE_DIR = sp["sd"], sp["probe"]
        RUN_DIR = os.path.join(PROBE_DIR, "run")
        PLUGIN_DIR = os.path.join(SD, "atmosphere/contents", TITLE, "romfs/skyline/plugins")
        EXEFS_MOD = os.path.join(sp["load"], TITLE, "skyline/exefs")
        a.eden_slot = slot
        note(f"ultimate: Eden slot {slot} ({sp['eden']})")
    elif emu_bg.eden_running():   # (the shared profile: stuck, unkillable Edens and the slots' don't count)
        die("an Eden instance is already running on the shared profile (one at a time: the probe's SD folder is shared)")
    vs_patch = os.path.join(SWITCH_BUILD, "vs_patch.bin")
    if not os.path.exists(vs_patch):
        die(f"no {vs_patch}: run probes/switch/run_probe.py once (it makes the demo route's VS patch)")
    target = os.path.join(BUILD, "switch-target")
    nro = os.path.join(target, "aarch64-skyline-switch/release/libsmashprobe.nro")
    plugin = os.path.join(ROOT, "probes/switch/plugin")
    srcs = [os.path.join(plugin, "src", f) for f in os.listdir(os.path.join(plugin, "src"))] + \
        [os.path.join(plugin, "Cargo.toml")]
    import fcntl
    os.makedirs(TMP, exist_ok=True)
    with open(os.path.join(TMP, "plugin.build.lock"), "w") as lk:   # (a warm pool's runs start together)
        fcntl.flock(lk, fcntl.LOCK_EX)
        if newer(nro, *srcs):
            note("building the Skyline plugin")
            cargo = os.path.join(HOME, ".cargo/bin")
            run_quiet([os.path.join(cargo, "cargo-skyline"), "skyline", "build", "--release"],
                      os.path.join(TMP, "plugin.build.log"), cwd=plugin,
                      env=dict(os.environ, CARGO_TARGET_DIR=target, PATH=cargo + ":" + os.environ.get("PATH", "")))
    # install as run_probe.py does (Skyline loader, nro_hook, the plugin)
    os.makedirs(EXEFS_MOD, exist_ok=True)
    os.makedirs(PLUGIN_DIR, exist_ok=True)
    for name in ("subsdk9", "main.npdm"):
        if not os.path.exists(os.path.join(EXEFS_MOD, name)):
            subprocess.run(["unzip", "-o", "-j", "-q", os.path.join(SWITCH_BUILD, "dl/skyline.zip"), "exefs/" + name,
                            "-d", EXEFS_MOD], check=True)
    shutil.copy(os.path.join(SWITCH_BUILD, "dl/libnro_hook.nro"), PLUGIN_DIR)
    shutil.copy(nro, PLUGIN_DIR)
    # the run: one script, the demo route, play mode
    shutil.rmtree(PROBE_DIR, ignore_errors=True)
    os.makedirs(RUN_DIR)
    with open(os.path.join(RUN_DIR, "args.txt"), "w") as f:
        f.write("scripts=1\nseed=keep\nticks_0=1\n")
    shutil.copy(script, os.path.join(RUN_DIR, "script_0.txt"))
    for flag in ("menu.txt", "rematch.txt", "demo", "play") + (("park",) if a.park else ()):
        open(os.path.join(RUN_DIR, flag), "w").close()
    shutil.copy(vs_patch, os.path.join(RUN_DIR, "vs_patch.bin"))
    # the router's place command (docs/PLAYTEST.md "place"): the marks for the plugin, and the subscription that hands it
    # the router's count (PlaceBridge); play mode with the router only, so traces never see either
    marks = resolve_marks("ultimate", a.stage_resolved)
    if marks and a.padrouter:
        with open(os.path.join(RUN_DIR, "place.txt"), "w") as f:
            f.write(marks + "\n")
        if a.placelog:
            open(os.path.join(RUN_DIR, "placelog"), "w").close()
        start_bridge = lambda: PlaceBridge(a.router_port, os.path.join(PROBE_DIR, "place.seq"))
        if a.park:   # (a parked Eden subscribes at its go: to the router of the session that takes it, not the one before)
            a.park_bridge = start_bridge
        else:
            start_bridge()
        note(f"ultimate: place marks {marks} (router port {a.router_port})")
    # config: a copy of the user's qt-config.ini (first run), player 1 and audio set here
    xdg = os.path.join(CACHE, "eden-padrouter-config" if a.padrouter else "eden-config")
    ini = os.path.join(xdg, "eden/qt-config.ini")
    user_ini = os.path.join(HOME, ".config/eden/qt-config.ini")
    if not os.path.exists(ini):
        os.makedirs(os.path.dirname(ini), exist_ok=True)
        shutil.copy(user_ini, ini)
    text = read(ini)
    # player 1: the adapter's bindings, or (--no-pads) the user's own; set only when switching between
    # the two, so bindings changed in Eden's input dialog stay
    on_gc = 'player_0_button_a="engine:gcpad' in text
    if a.padrouter:   # the router's DSU pad 0 (ours, every run)
        binds = eden_padrouter_bindings(a.dsu_port)
    elif a.no_pads and on_gc:
        binds = dict(re.findall(r"^(player_0_(?:button_[a-z]+|[lr]stick))=(.*)$", read(user_ini), re.M))
    elif not a.no_pads and not on_gc:
        binds = eden_gc_bindings()
    else:
        binds = {}
    controls = {}
    for k, v in binds.items():
        controls[k + "\\default"] = "false"
        controls[k] = v
    if a.padrouter:
        controls.update({"enable_udp_controller\\default": "false", "enable_udp_controller": "true",
                         "udp_input_servers\\default": "false", "udp_input_servers": f"127.0.0.1:{a.dsu_port}",
                         "player_0_connected\\default": "false", "player_0_connected": "true"})
        # player 2: --human 2 makes it a Pro Controller on the router's DSU pad 1 (its pad 2); otherwise unconnected
        # (the play route's CPU needs no controller)
        two = bool(ports[1] and ports[1]["human"])
        for k, v in (eden_padrouter_bindings(a.dsu_port, 1) if two else {}).items():
            controls[k + "\\default"] = "false"
            controls[k] = v
        controls.update({"player_1_type\\default": "false", "player_1_type": "0",
                         "player_1_connected\\default": "false", "player_1_connected": "true" if two else "false"})
    # no rumble (every player)
    controls.update({"vibration_enabled\\default": "false", "vibration_enabled": "false"})
    for n in range(8):
        controls[f"player_{n}_vibration_enabled\\default"] = "false"
        controls[f"player_{n}_vibration_enabled"] = "false"
    if controls:
        text = set_ini(text, "Controls", controls)
    # mute: muted at volume 0 on the user's own output engine. Not Eden's null sink: with it the game
    # never gets past loading the match (it waits on audio that never plays). A playtest's (--padrouter, not --headless)
    # is audio_muted alone, at the user's volume, so the router can unmute it live (the probes build's mute.req,
    # docs/PLAYTEST.md "Sound")
    m = re.search(r"^output_engine=(\d+)$", read(user_ini), re.M)
    v = re.search(r"^volume=(\d+)$", read(user_ini), re.M)
    vol0 = a.mute and (a.headless or not a.padrouter)
    text = set_ini(text, "Audio", {"output_engine\\default": "false", "output_engine": m.group(1) if m else "0",
                                   "volume\\default": "false", "volume": "0" if vol0 else (v.group(1) if v else "100"),
                                   "audio_muted\\default": "false", "audio_muted": "true" if a.mute or a.park else "false"})
    if a.window:
        text = place_eden(xdg, text, a.window)
    write_if_changed(ini, text)
    if slot is not None:   # the slot's own copy of these settings, on its own NAND / SD / load / dump folders
        dirs = {}
        for k, d in (("nand", sp["nand"]), ("sdmc", sp["sd"]), ("load", sp["load"]), ("dump", sp["dump"])):
            dirs.update({f"{k}_directory\\default": "false", f"{k}_directory": d})
        os.makedirs(os.path.join(sp["xdg_config"], "eden"), exist_ok=True)
        stext = set_ini(text, "Data%20Storage", dirs)
        if a.eden_offscreen:   # no window can exist (Qt's offscreen platform), the null renderer, nothing audible
            stext = set_ini(stext, "Renderer", {"backend\\default": "false", "backend": "2"})
            stext = set_ini(stext, "Debugging", {"perform_vulkan_check\\default": "false", "perform_vulkan_check": "false"})
            if emu_bg.eden_has_fast(cmd_exe):   # the probes build's paced null sink (probes/switch/NOTES.md "Slots"), else SDL's dummy driver
                stext = set_ini(stext, "Audio", {"output_engine\\default": "false", "output_engine": "3"})
        with open(os.path.join(sp["xdg_config"], "eden/qt-config.ini"), "w") as f:
            f.write(stext)
        if os.path.exists(os.path.join(xdg, "eden/window_state.ini")):
            shutil.copy(os.path.join(xdg, "eden/window_state.ini"), os.path.join(sp["xdg_config"], "eden/window_state.ini"))
        xdg = sp["xdg_config"]
        env.update(XDG_DATA_HOME=sp["xdg_data"], XDG_CACHE_HOME=sp["xdg_cache"])
    env.update(XDG_CONFIG_HOME=xdg, EDEN_PROBE_DIR=PROBE_DIR)
    if a.no_pads or a.padrouter:
        env["EDEN_NO_GC_ADAPTER"] = "1"
    if a.eden_offscreen:
        env.update(QT_QPA_PLATFORM="offscreen", SDL_AUDIODRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASH_NO_HID="1")
    if a.park:
        a.park_dirs = (PROBE_DIR, RUN_DIR)
        if not a.eden_offscreen or emu_bg.eden_has_window_park(cmd_exe):
            # the window invisible and inert until the go's window.req (offscreen there is no window; the request is answered)
            env["EDEN_PROBE_PARK_WINDOW"] = "1"
            a.park_window = True
    cmd = [cmd_exe, "-g", os.path.join(STUFF, "ultimate_13.0.2.nsp")]

    def shot(proc):
        req, png = os.path.join(PROBE_DIR, "shot.req"), os.path.join(PROBE_DIR, "shot.png")
        if os.path.exists(png):
            os.remove(png)
        open(req, "w").close()
        for _ in range(40):
            if os.path.exists(png) and not os.path.exists(req):
                out = os.path.join(TMP, "ultimate_shot.png")
                time.sleep(0.5)
                shutil.copy(png, out)
                return out
            time.sleep(0.25)
        return None
    dbg = os.path.join(PROBE_DIR, "debug.log")
    # (the match's first tick comes 4.6-4.9 s after that line, measured 2026-11-19 with the null and the Vulkan renderer;
    # the pipelines Eden builds at boot come before it: 7 s leaves a margin, the 14 s used before overshot by 9)
    shot.ready = (lambda: os.path.exists(dbg) and "player entries fixed at MeleeScene" in read(dbg), 7)
    return cmd, env, None, shot if a.shot else None


class Park:
    """--park (docs/PLAYTEST.md "Warm pool"): a pooled emulator held at the match's first fighter frame: Eden (Ultimate: the
    plugin's run flag `park`, probes/switch/plugin/src/park.rs) or Cemu (Smash 4: the probe's park=, probes/cemu/sm4sh_probe.c).
    poll() runs from the main wait: it says each boot step as the emulator's log shows it (Eden: the plugin's debug.log; Cemu:
    its own output) ("park: step NAME T s": the launcher shows them) and once when the probe waits ("park: ready"), carries out
    a go asked for by SIGUSR1 (the handler only sets a flag), watches the boot, and returns True when emu_match should end (its
    parent is gone: a launcher that crashed or was killed, so no orphan emulator keeps its slot; or --prewarm's caches are
    built) or an exit code (the boot failed twice).

    The boot watch: an emulator that dies, or has not reached the match's first frame `timeout` seconds after its launch, is
    killed by its exact pid and launched again in the same slot, once; a second failure ends emu_match with exit 3 (the
    launcher then starts that fighter again). The timeout is 90 s once the slot's Metal compiler cache is warm (an Eden boot
    takes 15-20 s, a Cemu one about 20), 240 s before (an Eden slot's first boot builds the cache: 65-110 s),
    --boot-timeout (or EMU_MATCH_BOOT_TIMEOUT) otherwise."""

    WARM_TIMEOUT, COLD_TIMEOUT = 90.0, 240.0

    def __init__(self, a, proc, relaunch):
        import emu_bg
        self.a, self.proc, self.relaunch = a, proc, relaunch
        self.probe, self.run = a.park_dirs
        self.t0, self.ready, self.asked, self.gone, self.started = time.time(), False, False, False, False
        self.seen = {}   # the boot's steps (BOOT_STEPS) with the time each first showed in the emulator's log
        self.parent = os.getppid()
        self.retried = False
        self.cemu = a.game == "sm4sh"
        self.emu = "Cemu" if self.cemu else "Eden"
        self.slot = a.cemu_slot if self.cemu else a.eden_slot
        self.steps = self.CEMU_BOOT_STEPS if self.cemu else self.BOOT_STEPS
        self.warm_step = "plugin"   # (Eden: past it the slot's Metal compiler cache is warm)
        self.log_from = 0   # (Cemu: where this launch's lines start in its log)
        self.windowed = bool(getattr(a, "pool_bundle", None))
        # (a Cemu pool slot's first boot takes what the later ones take, 12-13 s: probes/cemu/ADDRESSES.md "Warm pool")
        self.warm = self.cemu or not self.windowed or self._metal_warm()
        self.timeout = (a.boot_timeout or float(os.environ.get("EMU_MATCH_BOOT_TIMEOUT") or 0)   # (the env: tests)
                        or (self.WARM_TIMEOUT if self.warm else self.COLD_TIMEOUT))
        self._slot_file()
        note(f"park: {self.emu} {proc.pid} booting in slot {self.slot}"
             f"{'' if self.warm else ' (its first boot: the Metal compiler cache is built, about a minute more)'}; "
             f"the match waits at its start until SIGUSR1")
        self._test_hooks()

    def _metal_warm(self, mark=False):
        import emu_bg
        return emu_bg.eden_pool_metal_warm(self.slot, self.a.pool_bundle, mark=mark)

    def _set_pid(self):
        import emu_bg
        (emu_bg.cemu_slot_set_pid if self.cemu else emu_bg.eden_slot_set_pid)(self.slot, self.proc.pid)

    def _log_text(self):
        path = self.a.emu_log if self.cemu else os.path.join(self.probe, "debug.log")
        try:
            with open(path, "rb") as f:
                if self.cemu:
                    if os.path.getsize(path) < self.log_from:   # (the relaunch truncated it)
                        self.log_from = 0
                    f.seek(self.log_from)
                return f.read().decode(errors="replace")
        except OSError:
            return ""

    def _test_hooks(self):
        # tests (tools/test_eden_pool.py): EMU_MATCH_TEST_BOOT=stall freezes the first launch (SIGSTOP), =die kills it, so the
        # boot watch's relaunch runs
        how = os.environ.get("EMU_MATCH_TEST_BOOT") if not self.retried else None
        if how == "stall":
            os.kill(self.proc.pid, signal.SIGSTOP)
            note(f"park: test: {self.emu} {self.proc.pid} frozen (EMU_MATCH_TEST_BOOT=stall)")
        elif how == "die":
            os.kill(self.proc.pid, signal.SIGKILL)
            note(f"park: test: {self.emu} {self.proc.pid} killed (EMU_MATCH_TEST_BOOT=die)")

    def _slot_file(self):
        if self.a.slot_file:
            tmp = self.a.slot_file + ".tmp"
            with open(tmp, "w") as f:
                f.write(json.dumps({"slot": self.slot, "probe": self.probe, "emu": self.emu, "emu_pid": self.proc.pid,
                                    "eden_pid": self.proc.pid, "windowed": self.windowed}) + "\n")
            os.replace(tmp, self.a.slot_file)

    def ask(self):
        self.asked = True

    def booting(self):
        return not self.ready and not self.started

    def _write(self, name, text):
        tmp = os.path.join(self.probe, name + ".tmp")
        with open(tmp, "w") as f:
            f.write(text)
        os.replace(tmp, os.path.join(self.probe, name))

    def _tell_go(self):
        if not self.a.mute:
            self._write("mute.req", "0\n")   # (booted muted: heard from the go, as a cold start is; the router mutes it live)
        if os.environ.get("EMU_MATCH_TEST_ORDINARY") and self.cemu:
            # (tests, Cemu: the go's app and window changes without the opacity, the activation or the focus, so a headless
            # test can read window.state's "state ..." line for what a shown pooled Cemu is when another app has the focus)
            self._write("window.req", "ordinary\n")
        elif getattr(self.a, "park_window", False) and not os.environ.get("EMU_MATCH_TEST_NO_SHOW"):
            self._write("window.req", "show\n")   # (EMU_MATCH_TEST_NO_SHOW: tests on a display somebody uses keep it invisible)

    # where an Ultimate boot's time goes (probes/switch/NOTES.md "Warm pool"): a line of the plugin's debug.log per step
    BOOT_STEPS = (("plugin", "smashprobe: main"), ("system startup", "scene+ [SystemInitSaveScene"),
                  ("lua2cpp_common", "common loaded"), ("title", "scene+ [TitleScene"), ("demo taken over", "launch taken over"),
                  ("match built", "player entries fixed at MeleeScene"), ("first fighter frame", "park: waiting"))
    # a Smash 4 boot's (probes/cemu/ADDRESSES.md "Warm pool"): lines of Cemu's own output
    CEMU_BOOT_STEPS = (("game loaded", "[probe] cross_f build"), ("title", "[probe] direct: starting the match"),
                       ("match built", "[probe] player 0: select id"), ("first fighter frame", "[probe] park: waiting"))

    def _retry(self, why):
        """Kill the boot by its exact pid and launch it again in the slot, once; False when it was already retried."""
        import emu_bg
        old = self.proc.pid
        try:
            os.kill(old, signal.SIGKILL)   # (a frozen process ignores SIGTERM; the probes build's caches survive a kill)
        except OSError:
            pass
        for _ in range(50):
            if not emu_bg.alive(old):
                break
            time.sleep(0.1)
        if self.retried:
            note(f"park: {why}; {self.emu} {old} killed; the boot failed twice, giving up (the session starts cold)")
            return False
        self.retried = True
        for name in ("parked", "debug.log", "window.req", "mute.req", "window.state", "mute.state", "park.go"):
            try:
                os.remove(os.path.join(self.probe, name))
            except OSError:
                pass
        if self.cemu:   # (Cemu boots heard without its mute.req; a killed boot may leave its pipeline cache corrupt)
            self._write("mute.req", "1\n")
            moved = emu_bg.cemu_pool_recover_cache(self.slot) if "corrupt" in self._log_text() else []
            if moved:
                note(f"park: the slot's pipeline cache was corrupt; moved aside ({', '.join(moved)})")
            try:
                self.log_from = os.path.getsize(self.a.emu_log)
            except OSError:
                self.log_from = 0
        self.proc = self.relaunch()
        self.t0, self.seen = time.time(), {}
        self._set_pid()
        self._slot_file()
        if self.gone:   # (the go came already: the new emulator goes on through its match start, heard and shown)
            open(os.path.join(self.run, "park.go"), "w").close()
            self._tell_go()
        note(f"park: retry: {why}; {self.emu} {old} killed, {self.emu} {self.proc.pid} booting in slot {self.slot} (the one retry)")
        return True

    def poll(self):
        import emu_bg
        if self.booting():
            if len(self.seen) < len(self.steps):
                text = self._log_text()
                for name, marker in self.steps:
                    if name not in self.seen and marker in text:
                        self.seen[name] = time.time() - self.t0
                        note(f"park: step {name} {self.seen[name]:.1f} s")
                        if name == self.warm_step and self.windowed and not self.cemu:   # (the pipelines are built: the slot's Metal cache is warm now)
                            self._metal_warm(mark=True)
            if self.a.prewarm and self.warm_step in self.seen:
                note(f"prewarm: slot {self.slot} warm ({self.seen[self.warm_step]:.1f} s to the {self.warm_step})")
                return True
            try:
                with open(os.path.join(self.probe, "parked")) as f:
                    self.ready = f.read().strip() == "1" and not self.gone
            except OSError:
                pass
            if self.ready:
                note(f"park: ready: waiting at the match's start, {time.time() - self.t0:.1f} s after the launch")
                note("park: boot: " + ", ".join(f"{n} {self.seen[n]:.1f}" for n, _ in self.steps if n in self.seen)
                     + " s after the launch")
            elif self.gone and "first fighter frame" in self.seen:
                self.started = True
                note(f"park: the match started {time.time() - self.t0:.1f} s after the launch (the go came while it booted)")
            elif self.proc.poll() is not None:
                if not self._retry(f"the {self.emu} ended while booting"):
                    return 3
                self._test_hooks()
            elif time.time() - self.t0 > self.timeout:
                if not self._retry(f"no match start {self.timeout:.0f} s after the launch"):
                    return 3
                self._test_hooks()
        if self.asked and not self.gone:
            self.gone = True
            open(os.path.join(self.run, "park.go"), "w").close()
            if getattr(self.a, "park_bridge", None):
                self.a.park_bridge()
            self._tell_go()
            note(f"park: go ({'from the match start' if self.ready else 'while still booting'}), "
                 f"{time.time() - self.t0:.1f} s after the launch")
        if os.getppid() != self.parent:
            note("park: the parent is gone; ending")
            return True
        return False


def prewarm_pool(a):
    """--prewarm (docs/PLAYTEST.md "Warm pool"): each pool slot whose Metal compiler cache is cold booted on its own (this
    script again with --pool-slots N), one at a time, until its pipelines are built. SIGINT / SIGTERM stop it (the boot under
    way is ended by its own emu_match, the slot freed); so does its parent going away."""
    import emu_bg
    base, why = emu_bg.eden_pool_bundle()
    if not base:
        die("prewarm: " + why)
    want = [int(x) for x in a.pool_slots.split(",") if x.strip()] if a.pool_slots else emu_bg.eden_pool_slots()
    cold = [n for n in want if not emu_bg.eden_pool_metal_warm(n, os.path.join(emu_bg.CACHE, f"EdenPool-slot{n}.app"))]
    if not cold:
        note(f"prewarm: every pool slot is warm ({', '.join(map(str, want))})")
        return 0
    flags = {"stop": False}
    child = [None]

    def stop(*_):
        flags["stop"] = True
        if child[0] and child[0].poll() is None:
            child[0].send_signal(signal.SIGINT)
    signal.signal(signal.SIGINT, stop)
    signal.signal(signal.SIGTERM, stop)
    parent = os.getppid()
    for n in cold:
        if flags["stop"]:
            break
        ok, free = emu_bg.eden_pool_disk_ok()
        if not ok:
            die(f"prewarm: {free:.0f} GB free on the slots' volume, under the {emu_bg.POOL_MIN_FREE_GB} GB stop line")
        note(f"prewarm: slot {n}: booting until its pipelines are built (once per slot, about a minute)")
        t0 = time.time()
        child[0] = subprocess.Popen([sys.executable, os.path.abspath(__file__), "ultimate", "--p1", "mario", "--p2", "fox",
                                     "--prewarm", "--pool-slots", str(n)] + (["--window", ",".join(map(str, a.window))] if a.window else []))
        while child[0].poll() is None:
            if os.getppid() != parent:
                stop()
            time.sleep(0.2)
        note(f"prewarm: slot {n}: {'warm' if child[0].returncode == 0 and not flags['stop'] else 'stopped'} "
             f"after {time.time() - t0:.1f} s")
    return 130 if flags["stop"] else 0


# ---------------------------------------------------------------------------------------------- main

def engine_match(a, ports):
    """--engine: the same match in our own app (--quick): two players, the fighters, costumes and stage given."""
    app = os.path.join(ROOT, "build-fe/smashengine")
    if not os.path.exists(app):
        die(f"no {app}: build build-fe first")
    humans = [(i, p) for i, p in enumerate(ports) if p]
    if len(humans) > 2:
        note("engine: --quick plays two fighters; ports past the second are left out")
    if any(p["cpu"] for _, p in humans):
        note("engine: there's no CPU AI in the engine; a CPU port is a second player (the next pad or keyboard)")
    for flag in ("stock", "time"):
        if getattr(a, flag) is not None:
            note(f"engine: --{flag} isn't set on --quick (the match uses the game's default rules)")
    (_, p1), rest = humans[0], humans[1:2]
    cmd = [app, "--quick", "--game", a.game, "--fighter", p1["id"], "--no-picks"]
    if p1["costume"] is not None:
        cmd += ["--costume", str(p1["costume"])]
    if rest:
        p2 = rest[0][1]
        cmd += ["--fighter2", p2["id"]]
        if p2["costume"] is not None:
            cmd += ["--costume2", str(p2["costume"])]
    if a.stage:
        cmd += ["--stage", a.stage]   # the app matches the stage's id or label itself (fd, bf, final_destination ...)
    env = dict(os.environ)
    if a.mute:
        env["SDL_AUDIO_DRIVER"] = "dummy"
    if a.no_pads or a.headless:
        cmd.append("--no-pads")
    if a.shot:
        cmd += ["--ticks", str(int(a.shot * 60)), "--screenshot", os.path.join(TMP, f"engine_{a.game}_shot.png")]
    log = os.path.join(TMP, f"engine_{a.game}.log")
    who = ", ".join(f"P{n + 1} {p['id']}" for n, (_, p) in enumerate(humans[:2]))
    note(f"engine: {a.game}: {who}{' on ' + a.stage if a.stage else ''}; log {log}")
    with open(log, "w") as lf:
        rc = subprocess.run(cmd, env=env, stdout=lf, stderr=subprocess.STDOUT).returncode
    if rc:
        with open(log) as lf:
            err = [l.strip() for l in lf if "--stage" in l or "error" in l.lower()][-3:]
        die(f"engine exited with {rc}" + (": " + " | ".join(err) if err else ""))
    if a.shot:
        note(f"engine: screenshot {os.path.join(TMP, f'engine_{a.game}_shot.png')}")
    return 0


def main():
    ap = argparse.ArgumentParser(prog="tools/emu_match.sh", description="Quick-start a VS match in a game's emulator.")
    ap.add_argument("game", choices=GAMES)
    for i in range(1, MAX_PORTS + 1):
        ap.add_argument(f"--p{i}", metavar="FIGHTER", help=f"port {i}'s fighter (data/fighters.toml id)")
        ap.add_argument(f"--costume{i}", type=int, metavar="N", help=f"port {i}'s costume (the game's colour index)")
    ap.add_argument("--stage", help="stage (the probe's name or an alias; --list)")
    ap.add_argument("--cpu", default="", metavar="PORTS", help="comma list of CPU ports, e.g. 2,3")
    ap.add_argument("--human", default="", metavar="PORTS",
                    help="sm4sh, ultimate: ports other than 1 that stay human instead of the play route's CPU (only 2: Eden's "
                         "player 2 / a Cemu Pro Controller, with --padrouter the router's pad 2; Cemu without it: the adapter's "
                         "port 2, or with --no-pads a pad with no keys)")
    ap.add_argument("--cpu-level", type=int, default=9, metavar="N", help="CPU level 1-9 (default 9)")
    ap.add_argument("--cpu-idle", action="store_true",
                    help="melee: the CPUs start standing still (the game's training-mode Stop); with --padrouter the router's "
                         "CPU commands (the chord + B / X / Y / A, `padrouter bot`) switch each between that and fighting at "
                         "--cpu-level (docs/PLAYTEST.md §2)")
    ap.add_argument("--speedlog", action="store_true", help="melee, brawl: the probe logs every play tick with its time (the speed tests: ticks per second)")
    ap.add_argument("--placelog", action="store_true", help="melee, brawl, sm4sh, ultimate: the probe logs the fighters' state each tick after a place command (tests)")
    ap.add_argument("--cpulog", action="store_true", help="melee: the probe logs the CPUs' kind, state and place (tests)")
    ap.add_argument("--stock", type=int, metavar="N", help="stocks")
    ap.add_argument("--time", type=int, metavar="M", help="time limit in minutes (0 = none)")
    ap.add_argument("--items", choices=("on", "off"), default="off")
    ap.add_argument("--headless", action="store_true",
                    help="never take the focus: Melee/Brawl without a window, SSB64 a background app, Smash 4/Ultimate "
                         "agent copies launched in the background (tools/emu_bg.py); implied by --shot-exit")
    ap.add_argument("--mute", action="store_true", help="no audio (dummy/null backends)")
    ap.add_argument("--music", choices=("on", "off"), default="off",
                    help="the game's music (BGM): off (default) sets the game's own music volume to 0 from the probe, so "
                         "only sound effects and voices play; presentation only, nothing the traces record changes "
                         "(docs/PLAYTEST.md). SSB64, Melee and Brawl; Smash 4 and Ultimate not yet")
    ap.add_argument("--no-pads", action="store_true",
                    help="keyboard only: never open the GameCube adapter (or any HIDAPI pad)")
    ap.add_argument("--shot", type=float, metavar="SECONDS",
                    help=f"save a frame about SECONDS into the match to {TMP}/<game>_shot.png")
    ap.add_argument("--shot-exit", action="store_true", help="quit the emulator after --shot")
    ap.add_argument("--list", action="store_true", help="list the game's fighters and stages")
    ap.add_argument("--padrouter", action="store_true",
                    help="pads from tools/padrouter (DSU for Dolphin/Cemu/Eden, its input plugin for mupen64plus), settings "
                         "in CACHE/<emulator>-padrouter, the adapter never opened (docs/PLAYTEST.md)")
    ap.add_argument("--dsu-port", type=int, default=26760, help="the router's DSU port (--padrouter)")
    ap.add_argument("--router-port", type=int, default=26761, help="the router's client port (--padrouter: SSB64's input plugin, Melee's CPU commands)")
    ap.add_argument("--no-tick-lock", action="store_true",
                    help="(--padrouter) SSB64, Melee and Brawl take their pads live (DSU / the input plugin) instead of "
                         "asking the router for each match tick's pads at the game's own pad hook (docs/PLAYTEST.md §10)")
    ap.add_argument("--lock-log", metavar="FILE",
                    help="(--padrouter) the emulator side's tick lock: a line per match tick (the pads it was given); tests")
    ap.add_argument("--window", type=window_rect, metavar="X,Y,W,H",
                    help="the emulator's window frame in screen points (the main display's top-left 0,0), written into "
                         "its tool-managed settings (tools/playtest's layout; docs/PLAYTEST.md §9)")
    ap.add_argument("--padlog", action="store_true",
                    help="(--padrouter) log port 1's pad as the game reads it: Melee's probe, mupen64plus's RAM watch")
    ap.add_argument("--console-timing", action="store_true",
                    help="melee/brawl: boot at the console's speed (the disc's read timing, emulation at speed 1.0 "
                         "throughout) instead of the default fast boot: instant disc reads, and unthrottled with the "
                         "sound muted until the match's first tick, then speed 1.0 (docs/PLAYTEST.md)")
    ap.add_argument("--park", action="store_true",
                    help="sm4sh, ultimate (the playtest's warm pool, docs/PLAYTEST.md \"Warm pool\"): boot in a pool slot of its own and hold "
                         "the match at its first fighter frame until SIGUSR1 (the go: the match runs on, the window comes "
                         "on screen, the sound and the router's place start); windowed from the agent copy with the window "
                         "park (Cemu: always; with --headless no audio device either), or Eden offscreen with --headless; ends by itself when its parent is gone")
    ap.add_argument("--pool-slots", metavar="N,N,...", help="--park: the slots it may take (default tools/emu_bg.py eden_pool_slots / cemu_pool_slots)")
    ap.add_argument("--slot-file", metavar="FILE", help="--park: written (JSON: slot, probe folder, emulator and its pid) once the emulator is started")
    ap.add_argument("--boot-timeout", type=float, metavar="S",
                    help="--park: seconds from the launch to the match's first frame before the boot is killed and retried once "
                         "(default 90 once the slot's Metal compiler cache is warm, 240 before)")
    ap.add_argument("--prewarm", action="store_true",
                    help="ultimate, the windowed pool (docs/PLAYTEST.md \"Warm pool\"): boot each pool slot whose Metal compiler "
                         "cache is cold (--pool-slots, default all), one at a time, until its pipelines are built, then end it "
                         "(the once-per-slot minute no session should wait for); exits at once when every slot is warm")
    ap.add_argument("--engine", action="store_true",
                    help="open the same match in smashengine (build-fe/smashengine --quick) instead of the emulator")
    a = ap.parse_args()

    if a.list:
        list_game(a.game)
        return 0
    if a.prewarm:
        if a.game != "ultimate" or a.headless:
            die("--prewarm: ultimate's windowed pool only (a Smash 4 pool slot's first boot takes no longer than the others)")
        a.park, a.mute, a.padrouter = True, True, False
        if not a.pool_slots or "," in a.pool_slots:
            sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
            return prewarm_pool(a)
    cpus = {int(x) for x in a.cpu.split(",") if x.strip()}
    humans = {int(x) for x in a.human.split(",") if x.strip()}
    if humans - {2} or (humans and a.game not in ("sm4sh", "ultimate")) or humans & cpus:
        die("--human: only port 2, on sm4sh and ultimate (the other games take --cpu for their CPUs and leave the rest human)")
    if not 1 <= a.cpu_level <= 9:
        die("--cpu-level is 1-9")
    ports = []
    for i in range(1, MAX_PORTS + 1):
        name = getattr(a, f"p{i}")
        if not name:
            ports.append(None)
            if i in cpus:
                die(f"--cpu {i}: port {i} has no fighter")
            continue
        fid, probe = resolve_fighter(a.game, name)
        ports.append({"id": fid, "probe": probe, "cpu": i in cpus, "costume": getattr(a, f"costume{i}"),
                      "human": i in humans})
    if not any(ports):
        die("give at least --p1")
    if a.cpu_idle and a.game != "melee":
        note(f"{a.game}: --cpu-idle is Melee's only so far (its CPUs fight from the start)")
    if a.park and (a.game not in ("sm4sh", "ultimate") or a.shot or a.engine):
        die("--park: Smash 4's and Ultimate's play routes only (no --shot, no --engine)")
    if a.engine:
        return engine_match(a, ports)
    if a.game in ("sm4sh", "ultimate"):
        # the demo route: player 1 is the human (the GamePad / Eden's player 1), the rest are CPUs
        if not ports[0] or ports[0]["cpu"]:
            die(f"{a.game}: port 1 must be a human fighter (the play route has one human, player 1)")
        if any(ports[1:]) and not all(p["cpu"] or p["human"] for p in ports[1:] if p):
            note(f"{a.game}: ports 2-4 are CPUs on this route (one human, player 1; --human 2 makes player 2 human)")
        for p in ports[1:]:
            if p:
                p["cpu"] = not p["human"]
        if a.game == "ultimate" and (ports[2] or ports[3] or not ports[1]):
            die("ultimate: the play route takes two fighters, --p1 (you) and --p2 (CPU)")
        if any(p and p["costume"] is not None for p in ports):
            note(f"{a.game}: costumes aren't set on this route yet (ignored)")
        if a.stock and a.game == "sm4sh":   # (Ultimate's probe sets the stock rule from the script's `stocks`: probes/switch/NOTES.md "Stock matches")
            note(f"{a.game}: stock matches aren't set up on this route yet; the match is timed")
        if a.time is not None and a.time < 1:
            die(f"{a.game}: --time 1-99 on this route")
        if a.cpu_level != 9 and not (ports[1] and ports[1]["human"]):
            note(f"{a.game}: the CPU level isn't set on this route yet")
    a.stage_resolved = resolve_stage(a.game, a.stage) if a.stage else DEFAULT_STAGE[a.game]
    script = write_script(a.game, ports, a)

    env = dict(os.environ)
    if a.mute:
        env["SDL_AUDIO_DRIVER"] = "dummy"
    if a.no_pads or a.headless or a.padrouter:
        env["SDL_JOYSTICK_HIDAPI"] = "0"   # SDL's HIDAPI driver would open the GameCube adapter
    # Scripted runs (--headless, --shot-exit) never take the focus: Dolphin headless, mupen64plus as an SDL background
    # app, Cemu and Eden from agent copies launched in the background (tools/emu_bg.py)
    background = a.headless or a.shot_exit
    if background and a.game in ("melee", "brawl"):
        a.headless = True
    if background and a.game == "ssb64":
        env["SDL_MAC_BACKGROUND_APP"] = "1"
    if a.game == "ssb64":
        cmd, env, cwd, shot = ssb64(a, ports, script, env)
    elif a.game in ("melee", "brawl"):
        cmd, env, cwd, shot = dolphin(a.game, a, ports, script, env)
    elif a.game == "sm4sh":
        cmd, env, cwd, shot = sm4sh(a, ports, script, env)
    else:
        cmd, env, cwd, shot = ultimate(a, ports, script, env)

    log = os.path.join(TMP, f"{a.game}.log")
    if getattr(a, "eden_slot", None) is not None:   # (slot runs go on at once: each slot its own log)
        log = os.path.join(TMP, f"{a.game}.slot{a.eden_slot}.log")
    elif getattr(a, "cemu_slot", None) is not None:   # (Smash 4's pool slots: one log each)
        log = os.path.join(TMP, f"{a.game}.slot{a.cemu_slot}.log")
    a.emu_log = log
    who = ", ".join(f"P{i + 1} {p['id']}{' (CPU)' if p['cpu'] else ''}" for i, p in enumerate(ports) if p)
    note(f"{a.game}: {who} on {a.stage_resolved}; script {script}; emulator log {log}")
    offscreen = getattr(a, "eden_offscreen", False)

    def start_emulator():
        if getattr(a, "pool_bundle", None):
            # a windowed pooled Eden: the slot's agent copy with the window park, launched in the background (never activated,
            # no Dock icon); its window is shown invisible and inert (EDEN_PROBE_PARK_WINDOW) until the go
            sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
            import emu_bg
            extra = {k: v for k, v in env.items() if os.environ.get(k) != v}
            pid = emu_bg.launch(a.pool_bundle, cmd[1:], extra, log, hidden=False)
            if not pid:
                die(f"{a.game}: the emulator didn't start (log {log})")
            return emu_bg.Proc(pid)
        if background and a.game in ("sm4sh", "ultimate") and not offscreen:
            sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
            import emu_bg
            app = emu_bg.cemu_bundle() if a.game == "sm4sh" else emu_bg.eden_bundle()
            extra = {k: v for k, v in env.items() if os.environ.get(k) != v}   # (open passes only these)
            pid = emu_bg.launch(app, cmd[1:], extra, log, hidden=False)
            if not pid:
                die(f"{a.game}: the emulator didn't start (log {log})")
            return emu_bg.Proc(pid)
        with open(log, "w") as lf:
            # the emulator's own output goes to the log only (Cemu and Eden may print key material)
            return subprocess.Popen(cmd, env=env, cwd=cwd, stdout=lf, stderr=subprocess.STDOUT, start_new_session=True)
    if getattr(a, "cemu_slot", None) is not None:   # (`open -o` appends: the boot steps are read from this launch's lines)
        open(log, "w").close()
    proc = start_emulator()
    note(f"emulator pid {proc.pid} ({time.time() - T_START:.2f} s after emu_match's start)")
    if getattr(a, "eden_slot", None) is not None:   # (the slot's lock names its Eden: eden_running leaves it out)
        import emu_bg
        emu_bg.eden_slot_set_pid(a.eden_slot, proc.pid)
    elif getattr(a, "cemu_slot", None) is not None:
        import emu_bg
        emu_bg.cemu_slot_set_pid(a.cemu_slot, proc.pid)
    park = Park(a, proc, start_emulator) if a.park else None
    if a.game == "sm4sh":   # the probe's input watch ("sm4sh probe: play: ..."), repeated here: a session's emu_match.out keeps it
        import threading
        threading.Thread(target=relay_probe_lines, args=(log, "sm4sh probe: play: ", proc), daemon=True).start()
    if offscreen:   # the window check of run_probe.py --headless (winwatch, read-only): our Eden is killed if it ever owns one
        import importlib.util
        import threading
        spec = importlib.util.spec_from_file_location("ult_run_probe", os.path.join(ROOT, "probes/switch/run_probe.py"))
        rp = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(rp)
        winwatch = rp.ensure_winwatch()
        if not winwatch:
            proc.kill()
            die("ultimate --headless needs winwatch (clang) for its window check")
        wstate = {"seen": 0, "bad": None, "stop": False}
        threading.Thread(target=rp.window_watchdog, args=(winwatch, proc, wstate), daemon=True).start()

    # Asked to end (SIGINT/SIGTERM: a verify session's end, or the shot taken): the emulator is told to quit and the
    # wait below reaps it, killing it if it takes over kill_after (10 s; Eden 2 s, Cemu 3 s). The handler itself never waits: it runs on the main thread
    # inside proc.wait(), which holds Popen's waitpid lock, so a wait there could not reap the emulator and every stop
    # took the full timeout and a SIGKILL (a verify session's End took 10 s; Dolphin was gone after about 1).
    stopping = []
    # DolphinQt answers the first signal by pressing the Wii's power button for a Wii game (Brawl shuts itself down,
    # about 1.8 s even without a window; a verify session's window took 10 s) and installs its handler with
    # SA_RESETHAND, so a second signal ends it at once (Source/Core/DolphinQt/MainWindow.cpp InstallSignalHandler,
    # RequestStop). The no-GUI build exits on the first signal by itself: it gets one.
    second_signal_after = 1.0 if a.game in ("melee", "brawl") and not a.headless else None
    # How long the emulator gets to quit before it is killed. Eden and Cemu spend their shutdown on the emulated
    # console's teardown and cache flushes, which a playtest has no use for (the settings are the session's private
    # copy), so a verify session's end waits only a moment for them.
    kill_after = {"ultimate": 2.0, "sm4sh": 3.0}.get(a.game, 10.0)

    def current():   # (a pooled boot that stalled or died is relaunched once: Park.proc is the live one)
        return park.proc if park else proc

    def stop(*_, code=130):
        if not stopping:
            stopping.append((time.time(), code))
            try:
                current().terminate()
            except OSError:
                pass

    def finish():
        resent = False
        while True:
            if park and not stopping:
                end = park.poll()
                if end:
                    stop(code=0 if end is True else end)
            try:
                rc = current().wait(0.05 if stopping or (park and not park.gone) else 0.5)
                if park and not stopping and park.booting():   # (died while booting: Park.poll relaunches it once)
                    continue
                break
            except subprocess.TimeoutExpired:
                if stopping and second_signal_after and not resent and time.time() - stopping[0][0] > second_signal_after:
                    resent = True
                    try:
                        current().terminate()
                    except OSError:
                        pass
                if stopping and time.time() - stopping[0][0] > kill_after:
                    current().kill()
                    rc = current().wait()
                    break
        return stopping[0][1] if stopping else rc
    signal.signal(signal.SIGINT, stop)
    signal.signal(signal.SIGTERM, stop)
    if park:
        signal.signal(signal.SIGUSR1, lambda *_: park.ask())

    if a.shot and shot:
        # ssb64, melee and brawl capture by frame count themselves; sm4sh and ultimate a time after
        # the probe's log says the match is being built (shot.ready: seconds from then to the first tick)
        deadline = time.time() + 300
        ready = getattr(shot, "ready", None)
        if ready:
            while time.time() < deadline and proc.poll() is None and not stopping and not ready[0]():
                time.sleep(1)
            if not stopping:
                time.sleep(ready[1] + a.shot)
        got = None
        while time.time() < deadline and proc.poll() is None and not stopping:
            got = shot(proc)
            if got:
                break
            time.sleep(1)
        note(f"shot: {got}" if got else "shot: none saved")
        if a.shot_exit:
            stop(code=0 if got else 1)
    return finish()


if __name__ == "__main__":
    sys.exit(main())
