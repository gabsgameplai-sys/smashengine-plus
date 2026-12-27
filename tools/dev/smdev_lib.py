"""smdev_lib.py: shared plumbing for tools/dev/smdev.py (docs/PORTING.md).

Finds the build trees, the game images (the same order the engine uses: flag, environment
variable, default; engine/frontend/gamedata.h), the decomps and the output folder, runs the
engine's own CLI tools, and draws plots without third-party modules (a tiny PNG writer).

A tool's stderr is filtered of long hex strings.
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HOME = os.path.expanduser("~")
OUT_DEFAULT = os.environ.get("SMDEV_OUT", "/tmp/smashengine/dev")
STUFF = os.path.expandvars("$SM_GAMEDATA_DIR")   # the game images (engine/core/sm_imagepath.h)
CACHE_ROOT = os.path.expandvars("$SM_CACHE_DIR")


def _main_checkout(root):
    """The main checkout of the repo `root` belongs to (a worktree's shares its build-sim and ultx), else root."""
    try:
        d = subprocess.run(["git", "-C", root, "rev-parse", "--path-format=absolute", "--git-common-dir"],
                           capture_output=True, text=True, timeout=10).stdout.strip()
        return os.path.dirname(d) if d else root
    except OSError:
        return root


MAIN_CHECKOUT = _main_checkout(ROOT)

GAMES = ("ssb64", "melee", "brawl", "sm4sh", "ultimate")

# Per game: (environment variable, default path; Brawl is an extracted game folder), as engine/frontend/gamedata.h.
IMAGES = {
    "ssb64": ("SSB64_ROM", f"{STUFF}/smash_64.z64"),
    "melee": ("MELEE_ISO", f"{STUFF}/melee_usa.iso"),
    "brawl": ("BRAWL_ISO", os.path.expandvars("$SM_CACHE_DIR/brawl_extract")),
    "sm4sh": ("SM4SH_WUA", f"{STUFF}/smash_wiiu_dlc.wua"),
    "ultimate": ("ULT_ARC", f"{STUFF}/ultimate_work/romfs_patched/data.arc"),
}
DECOMPS = {"ssb64": os.path.join(HOME, "decomps/ssb64"), "melee": os.path.join(HOME, "decomps/melee")}

# Long hex strings never reach the terminal from a tool's stderr.
_KEY_HINT = re.compile(r"[0-9a-fA-F]{32}")


def die(msg, code=2):
    sys.stderr.write(f"smdev: {msg}\n")
    sys.exit(code)


def note(msg):
    sys.stderr.write(f"smdev: {msg}\n")


def build_dir(prefer_fe=True):
    """The build tree holding the tools: $SMDEV_BUILD, else ROOT/build-fe, ROOT/build, then the main
    checkout's (a worktree shares the user's trees when it has none of its own)."""
    env = os.environ.get("SMDEV_BUILD")
    if env:
        return env
    cands = []
    roots = [ROOT]
    main = _main_checkout()
    if main and main != ROOT:
        roots.append(main)
    for r in roots:
        names = ("build-fe", "build") if prefer_fe else ("build", "build-fe")
        cands += [os.path.join(r, n) for n in names]
    for c in cands:
        if os.path.isfile(os.path.join(c, "CMakeCache.txt")):
            return c
    die("no build tree (configure one: cmake -S . -B build -G Ninja && cmake --build build), or set SMDEV_BUILD")


def _main_checkout():
    git = os.path.join(ROOT, ".git")
    if os.path.isfile(git):   # a worktree: "gitdir: <main>/.git/worktrees/<name>"
        with open(git) as f:
            m = re.match(r"gitdir:\s*(.*)/\.git/worktrees/", f.read().strip())
        return m.group(1) if m else None
    return ROOT


def tool(name):
    p = os.path.join(build_dir(), name)
    if not os.path.isfile(p):
        alt = os.path.join(build_dir(prefer_fe=False), name)
        if os.path.isfile(alt):
            return alt
        die(f"{name} isn't built in {build_dir()} (cmake --build {build_dir()} --target {name})")
    return p


def image(game, override=None, must=True):
    env, default = IMAGES[game]
    p = override or os.environ.get(env) or default
    if must and not os.path.exists(p):
        die(f"{game}: no game data at {p} (set ${env} or pass --image)", 3)
    return p


def outdir(*parts):
    d = os.path.join(OUT_DEFAULT, *parts)
    os.makedirs(d, exist_ok=True)
    return d


def safe_stderr(text):
    """A tool's stderr with any line holding a long hex string dropped."""
    return "".join(l for l in text.splitlines(True) if not _KEY_HINT.search(l))


def run(cmd, capture=True, check=True, env=None, cwd=None, timeout=None):
    """Run an engine tool. Returns stdout (str) when capture; stderr is filtered (safe_stderr)."""
    e = dict(os.environ)
    e.setdefault("SDL_AUDIO_DRIVER", "dummy")
    if env:
        e.update(env)
    if os.environ.get("SMDEV_ECHO"):
        note("$ " + " ".join(_q(c) for c in cmd))
    r = subprocess.run(cmd, stdout=subprocess.PIPE if capture else None, stderr=subprocess.PIPE,
                       stdin=subprocess.DEVNULL, text=True, env=e, cwd=cwd, timeout=timeout)
    err = safe_stderr(r.stderr or "")
    if err.strip():
        sys.stderr.write(err)
    if check and r.returncode != 0:
        die(f"{os.path.basename(cmd[0])} exited {r.returncode}", r.returncode)
    return r.stdout if capture else ""


def _q(s):
    return s if re.match(r"^[\w@%+=:,./-]+$", s) else "'" + s.replace("'", "'\\''") + "'"


def emit(text, out=None):
    """Print, and also save to `out` when given."""
    if out:
        os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
        with open(out, "w") as f:
            f.write(text)
        note(f"wrote {out}")
    sys.stdout.write(text)
    if text and not text.endswith("\n"):
        sys.stdout.write("\n")


def hexdump(data, base=0, width=16, limit=None):
    if limit is not None:
        data = data[:limit]
    lines = []
    for i in range(0, len(data), width):
        chunk = data[i:i + width]
        hx = " ".join(f"{b:02x}" for b in chunk)
        asc = "".join(chr(b) if 32 <= b < 127 else "." for b in chunk)
        lines.append(f"{base + i:08x}  {hx:<{width * 3}} {asc}")
    return "\n".join(lines) + "\n"


def grep(pattern, paths, flags="-rn", include=None, maxn=200):
    """grep -E over source trees; returns lines (never fails)."""
    cmd = ["grep", "-E", flags] + ([f"--include={i}" for i in include] if include else []) + [pattern] + paths
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    return r.stdout.splitlines()[:maxn]


# ------------------------------------------------------------------------------------------- plotting

class Canvas:
    """A small RGB raster with lines, crosses, rectangles and a 3x5 pixel font; saves PNG and keeps an
    SVG of the same drawing (world coordinates mapped with fit())."""

    def __init__(self, w=1200, h=800, bg=(250, 250, 250)):
        self.w, self.h = w, h
        self.px = bytearray(bytes(bg) * (w * h))
        self.svg = []
        self.sx = self.sy = 1.0
        self.ox = self.oy = 0.0

    def fit(self, xmin, xmax, ymin, ymax, margin=40):
        sx = (self.w - 2 * margin) / max(xmax - xmin, 1e-6)
        sy = (self.h - 2 * margin) / max(ymax - ymin, 1e-6)
        s = min(sx, sy)
        self.sx = self.sy = s
        self.ox = margin - xmin * s + ((self.w - 2 * margin) - (xmax - xmin) * s) / 2
        self.oy = margin + ymax * s + ((self.h - 2 * margin) - (ymax - ymin) * s) / 2

    def map(self, x, y):
        return self.ox + x * self.sx, self.oy - y * self.sy

    def _plot(self, x, y, c):
        if 0 <= x < self.w and 0 <= y < self.h:
            i = (y * self.w + x) * 3
            self.px[i:i + 3] = bytes(c)

    def _line_px(self, x0, y0, x1, y1, c, thick=1):
        x0, y0, x1, y1 = int(round(x0)), int(round(y0)), int(round(x1)), int(round(y1))
        dx, dy = abs(x1 - x0), -abs(y1 - y0)
        sx, sy = (1 if x0 < x1 else -1), (1 if y0 < y1 else -1)
        err = dx + dy
        n = 0
        while True:
            for ox in range(-(thick // 2), thick - thick // 2):
                for oy in range(-(thick // 2), thick - thick // 2):
                    self._plot(x0 + ox, y0 + oy, c)
            if (x0 == x1 and y0 == y1) or n > 20000:
                break
            n += 1
            e2 = 2 * err
            if e2 >= dy:
                err += dy
                x0 += sx
            if e2 <= dx:
                err += dx
                y0 += sy

    def line(self, a, b, c=(0, 0, 0), thick=2, dash=False):
        (x0, y0), (x1, y1) = self.map(*a), self.map(*b)
        if dash:
            steps = max(1, int(((x1 - x0) ** 2 + (y1 - y0) ** 2) ** 0.5 / 8))
            for i in range(0, steps, 2):
                t0, t1 = i / steps, min(1, (i + 1) / steps)
                self._line_px(x0 + (x1 - x0) * t0, y0 + (y1 - y0) * t0, x0 + (x1 - x0) * t1, y0 + (y1 - y0) * t1, c, thick)
        else:
            self._line_px(x0, y0, x1, y1, c, thick)
        da = ' stroke-dasharray="6 6"' if dash else ""
        self.svg.append(f'<line x1="{x0:.1f}" y1="{y0:.1f}" x2="{x1:.1f}" y2="{y1:.1f}" stroke="rgb{tuple(c)}" '
                        f'stroke-width="{thick}"{da}/>')

    def rect(self, xmin, ymin, xmax, ymax, c=(200, 0, 0), dash=True):
        self.line((xmin, ymin), (xmax, ymin), c, 1, dash)
        self.line((xmax, ymin), (xmax, ymax), c, 1, dash)
        self.line((xmax, ymax), (xmin, ymax), c, 1, dash)
        self.line((xmin, ymax), (xmin, ymin), c, 1, dash)

    def cross(self, x, y, c=(0, 120, 255), r=6):
        X, Y = self.map(x, y)
        self._line_px(X - r, Y, X + r, Y, c, 2)
        self._line_px(X, Y - r, X, Y + r, c, 2)
        self.svg.append(f'<circle cx="{X:.1f}" cy="{Y:.1f}" r="{r}" fill="none" stroke="rgb{tuple(c)}"/>')

    def text(self, x, y, s, c=(0, 0, 0), world=True, scale=2):
        X, Y = self.map(x, y) if world else (x, y)
        cx = int(X)
        for ch in str(s).upper():
            g = _FONT.get(ch, _FONT["?"])
            for row in range(5):
                for col in range(3):
                    if g[row] >> (2 - col) & 1:
                        for a in range(scale):
                            for b in range(scale):
                                self._plot(cx + col * scale + a, int(Y) + row * scale + b, c)
            cx += 4 * scale
        self.svg.append(f'<text x="{X:.1f}" y="{Y + 10:.1f}" font-size="12" fill="rgb{tuple(c)}">{_xml(s)}</text>')

    def save(self, path):
        raw = b"".join(b"\x00" + bytes(self.px[y * self.w * 3:(y + 1) * self.w * 3]) for y in range(self.h))

        def chunk(t, d):
            return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

        png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", self.w, self.h, 8, 2, 0, 0, 0)) \
            + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b"")
        os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
        with open(path, "wb") as f:
            f.write(png)
        svg = os.path.splitext(path)[0] + ".svg"
        with open(svg, "w") as f:
            f.write(f'<svg xmlns="http://www.w3.org/2000/svg" width="{self.w}" height="{self.h}">'
                    f'<rect width="100%" height="100%" fill="#fafafa"/>' + "".join(self.svg) + "</svg>\n")
        return path, svg


def _xml(s):
    return str(s).replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


# 3x5 glyphs, rows top to bottom, 3 bits each.
_FONT = {
    "0": (7, 5, 5, 5, 7), "1": (2, 6, 2, 2, 7), "2": (7, 1, 7, 4, 7), "3": (7, 1, 7, 1, 7), "4": (5, 5, 7, 1, 1),
    "5": (7, 4, 7, 1, 7), "6": (7, 4, 7, 5, 7), "7": (7, 1, 1, 1, 1), "8": (7, 5, 7, 5, 7), "9": (7, 5, 7, 1, 7),
    "A": (2, 5, 7, 5, 5), "B": (6, 5, 6, 5, 6), "C": (7, 4, 4, 4, 7), "D": (6, 5, 5, 5, 6), "E": (7, 4, 6, 4, 7),
    "F": (7, 4, 6, 4, 4), "G": (7, 4, 5, 5, 7), "H": (5, 5, 7, 5, 5), "I": (7, 2, 2, 2, 7), "J": (1, 1, 1, 5, 7),
    "K": (5, 5, 6, 5, 5), "L": (4, 4, 4, 4, 7), "M": (5, 7, 7, 5, 5), "N": (6, 5, 5, 5, 5), "O": (7, 5, 5, 5, 7),
    "P": (7, 5, 7, 4, 4), "Q": (7, 5, 5, 7, 1), "R": (7, 5, 6, 5, 5), "S": (7, 4, 7, 1, 7), "T": (7, 2, 2, 2, 2),
    "U": (5, 5, 5, 5, 7), "V": (5, 5, 5, 5, 2), "W": (5, 5, 7, 7, 5), "X": (5, 5, 2, 5, 5), "Y": (5, 5, 2, 2, 2),
    "Z": (7, 1, 2, 4, 7), " ": (0, 0, 0, 0, 0), "-": (0, 0, 7, 0, 0), ".": (0, 0, 0, 0, 2), ":": (0, 2, 0, 2, 0),
    "_": (0, 0, 0, 0, 7), "/": (1, 1, 2, 4, 4), "(": (1, 2, 2, 2, 1), ")": (4, 2, 2, 2, 4), "?": (7, 1, 2, 0, 2),
    "=": (0, 7, 0, 7, 0), "+": (0, 2, 7, 2, 0), ",": (0, 0, 0, 2, 4), "#": (5, 7, 5, 7, 5),
}


def which(name):
    return shutil.which(name)
