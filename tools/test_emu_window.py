#!/usr/bin/env python3
"""test_emu_window.py: emu_match.py --window (docs/PLAYTEST.md §9), on temporary folders only (ctest tools_emu_window).

The window frames go into each emulator's own settings in our copies: a Qt saveGeometry() blob for Dolphin's render
window (Qt.ini) and Eden's main window (window_state.ini), Dolphin.ini's [Display] for its no-GUI build, Cemu's
settings.xml. Checks the blob's format against one Qt wrote (an Eden window_state.ini), the round trip, and that the
rest of each file is kept."""
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import emu_match as E  # noqa: E402

FAILS = []


def check(cond, what):
    if not cond:
        FAILS.append(what)
        print(f"FAIL: {what}")


def ini_value(text, section, key):
    cur = None
    for line in text.splitlines():
        if line.startswith("["):
            cur = line.strip()[1:-1]
        elif cur == section and line.split("=", 1)[0] == key:
            return line.split("=", 1)[1]
    return None


def main():
    # a geometry Qt itself wrote (Eden 0.x on macOS, Qt 6): frame 620,269 .. 2325,1256, client from y 297
    qt_written = (r"@ByteArray(\x1\xd9\xd0\xcb\0\x3\0\0\0\0\x2l\0\0\x1\r\0\0\t\x15\0\0\x4\xe8\0\0\x2l\0\0\x1)\0\0\t\x15\0\0\x4\xe8"
                  r"\0\0\0\0\0\0\0\0\n\0\0\0\x2l\0\0\x1)\0\0\t\x15\0\0\x4\xe8)")
    b = E.qsettings_unbytes(qt_written)
    check(b is not None and len(b) == 66, f"Qt's own blob decodes to 66 bytes (got {len(b) if b else None})")
    check(E.parse_qt_geometry(b) == (620, 269, 1706, 988), f"Qt's own blob's frame (got {E.parse_qt_geometry(b)})")
    ours = E.qt_geometry(620, 269, 1706, 988)
    check(len(ours) == len(b), "our blob has Qt's length")
    check(ours[:8] == b[:8], "our blob's magic and version (3.0)")
    check(ours[8:24] == b[8:24], "our frame rectangle is Qt's")
    check(ours[24:40] == b[24:40] and ours[50:] == b[50:], "our client rectangle (below a 28-point title bar) is Qt's")
    check(E.qsettings_unbytes(E.qsettings_bytes(ours)) == ours, "our @ByteArray round trip")
    check(E.parse_qt_geometry(E.qt_geometry(-1920, 40, 800, 480)) == (-1920, 40, 800, 480), "a negative x round trip")
    for bad in ("1,2,3", "a,b,c,d", "0,0,0,400", "0,0,400,20"):
        try:
            E.window_rect(bad)
            check(False, f"--window {bad} is refused")
        except Exception:
            pass
    check(E.window_rect("0,509,790,473") == [0, 509, 790, 473], "--window parses")

    rect = [0, 509, 790, 473]
    with tempfile.TemporaryDirectory(prefix="emu_window_") as tmp:
        # Dolphin: Dolphin.ini [Display] (kept: the rest of the file) and Qt.ini renderwidget/geometry
        user = os.path.join(tmp, "dolphin-padrouter")
        os.makedirs(os.path.join(user, "Config"))
        with open(os.path.join(user, "Config/Dolphin.ini"), "w") as f:
            f.write(E.DOLPHIN_INI + "[Display]\nRenderToMain = True\nKeepWindowOnTop = False\n")
        with open(os.path.join(user, "Config/Qt.ini"), "w") as f:
            f.write("[mainwindow]\nstate=@ByteArray(\\0\\0)\n")
        E.place_dolphin(user, rect)
        d = E.read(os.path.join(user, "Config/Dolphin.ini"))
        check(ini_value(d, "Display", "RenderToMain") == "False", "Dolphin: RenderToMain off")
        check(ini_value(d, "Display", "RenderWindowXPos") == "0" and ini_value(d, "Display", "RenderWindowYPos") == str(509 + E.TITLEBAR),
              "Dolphin: the no-GUI window's position")
        check(ini_value(d, "Display", "RenderWindowWidth") == "790" and ini_value(d, "Display", "RenderWindowHeight") == str(473 - E.TITLEBAR),
              "Dolphin: the no-GUI window's size")
        check("SkipIPL = True" in d and "KeepWindowOnTop = False" in d,
              "Dolphin.ini keeps its other settings")
        q = E.read(os.path.join(user, "Config/Qt.ini"))
        g = ini_value(q, "renderwidget", "geometry")
        check(g is not None and E.parse_qt_geometry(E.qsettings_unbytes(g)) == tuple(rect), "Dolphin: renderwidget/geometry")
        check("state=@ByteArray(\\0\\0)" in q, "Qt.ini keeps its other keys")
        # Cemu: settings.xml window_position / window_size (both the blocks Cemu writes and their absence)
        cemu = ("<content>\n    <fullscreen>false</fullscreen>\n    <window_position>\n        <x>-1</x>\n        <y>-1</y>\n"
                "    </window_position>\n    <window_size>\n        <x>-1</x>\n        <y>-1</y>\n    </window_size>\n"
                "    <window_maximized>true</window_maximized>\n    <open_pad>false</open_pad>\n</content>\n")
        out = E.place_cemu(cemu, rect)
        check("<window_position>\n        <x>0</x>\n        <y>509</y>\n    </window_position>" in out, "Cemu: window_position")
        check("<window_size>\n        <x>790</x>\n        <y>473</y>\n    </window_size>" in out, "Cemu: window_size")
        check("<window_maximized>false</window_maximized>" in out and out.count("<window_position>") == 1, "Cemu: not maximized, once")
        out2 = E.place_cemu("<content>\n    <fullscreen>false</fullscreen>\n</content>\n", rect)
        check("<x>790</x>" in out2 and "<y>509</y>" in out2, "Cemu: the blocks added when missing")
        # Eden: window_state.ini [General] geometry (its other keys kept), qt-config.ini: one window, not full screen
        xdg = os.path.join(tmp, "eden-padrouter-config")
        os.makedirs(os.path.join(xdg, "eden"))
        with open(os.path.join(xdg, "eden/window_state.ini"), "w") as f:
            f.write("[General]\ngameListHeaderState=@ByteArray(\\0\\x1)\ngeometry=@ByteArray(\\0)\nstate=@ByteArray(\\0\\0)\n")
        qtc = E.place_eden(xdg, "[UI]\nfullscreen\\default=true\nfullscreen=true\ntheme=default\n", rect)
        w = E.read(os.path.join(xdg, "eden/window_state.ini"))
        check(E.parse_qt_geometry(E.qsettings_unbytes(ini_value(w, "General", "geometry"))) == tuple(rect), "Eden: geometry")
        check("gameListHeaderState=@ByteArray(\\0\\x1)" in w and "state=@ByteArray(\\0\\0)" in w, "window_state.ini keeps its keys")
        check(ini_value(qtc, "UI", "fullscreen") == "false" and ini_value(qtc, "UI", "singleWindowMode") == "true"
              and "theme=default" in qtc, "Eden: not full screen, one window, the rest kept")
    if FAILS:
        print(f"tools_emu_window: {len(FAILS)} failed")
        return 1
    print("tools_emu_window: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
