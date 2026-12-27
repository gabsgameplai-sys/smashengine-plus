import os
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = "/tmp/smashengine/css_mockup"
os.makedirs(OUT, exist_ok=True)
os.chdir(OUT)
import math, subprocess, sys
W, H = 1920, 1080
N = 216          # every vanilla + mod character cell (research/mods_roster.md)
ASPECT = 1.25    # cell w:h
GAP = 4
FONT = "/System/Library/Fonts/SFNS.ttf"
PC = ["#e8413c", "#3c78e8", "#f0c030", "#3cc060"]
# per-source tint: vanilla games then mods
SRC = [("#5a4a3a", 12), ("#3a4a6a", 14), ("#4a3a6a", 13), ("#3a5a5a", 19), ("#6a3a4a", 31),
       ("#56566e", 127)]

def fit(aw, ah):
    best = None
    for cols in range(1, N + 1):
        rows = math.ceil(N / cols)
        cw = (aw - (cols - 1) * GAP) / cols
        ch = (ah - (rows - 1) * GAP) / rows
        w = min(cw, ch * ASPECT)
        if w <= 0: continue
        if not best or w > best[0]: best = (w, cols, rows)
    return best

def text(o, x, y, s, col, t, font=FONT):
    t = t.replace("'", "\\'")
    o.append(f"font '{font}' font-size {s} fill '{col}' stroke none text {x:.0f},{y:.0f} '{t}'")

def rect(o, x, y, w, h, fill, stroke="none", sw=1):
    o.append(f"fill '{fill}' stroke '{stroke}' stroke-width {sw} rectangle {x:.1f},{y:.1f} {x+w:.1f},{y+h:.1f}")

def figure(o, cx, top, h, col):
    # a stand-in fighter silhouette: head, body, legs
    r = h * 0.09
    o.append(f"fill '{col}' stroke none circle {cx:.0f},{top+r:.0f} {cx+r:.0f},{top+r:.0f}")
    o.append(f"fill '{col}' stroke none roundrectangle {cx-h*0.13:.0f},{top+2.2*r:.0f} {cx+h*0.13:.0f},{top+h*0.62:.0f} 8,8")
    o.append(f"fill '{col}' stroke none rectangle {cx-h*0.11:.0f},{top+h*0.6:.0f} {cx-h*0.02:.0f},{top+h:.0f}")
    o.append(f"fill '{col}' stroke none rectangle {cx+h*0.02:.0f},{top+h*0.6:.0f} {cx+h*0.11:.0f},{top+h:.0f}")

def grid(o, gx, gy, aw, ah):
    w, cols, rows = fit(aw, ah)
    h = w / ASPECT
    tw = cols * w + (cols - 1) * GAP
    th = rows * h + (rows - 1) * GAP
    x0 = gx + (aw - tw) / 2
    y0 = gy + (ah - th) / 2
    i = 0
    tints = [c for c, n in SRC for _ in range(n)]
    for k in range(N):
        r, c = divmod(k, cols)
        x = x0 + c * (w + GAP); y = y0 + r * (h + GAP)
        rect(o, x, y, w, h, tints[k], "#8a8aa8" if k == 40 else "#15151f", 3 if k == 40 else 1)
        figure(o, x + w / 2, y + h * 0.12, h * 0.8, "#00000055")
    return w, h, cols, rows

def panel(o, x, y, w, h, p, vertical):
    rect(o, x, y, w, h, "#1e1e2e", PC[p], 3)
    fh = h * (0.62 if vertical else 0.6)
    figure(o, x + w / 2, y + h * 0.12, fh, "#3a3a52")
    text(o, x + 8, y + 26, 22, PC[p], f"P{p+1}")
    rect(o, x, y + h - min(44, h * 0.18), w, min(44, h * 0.18), "#0a0a12e0")
    text(o, x + 8, y + h - min(44, h * 0.18) + min(28, h * 0.12), min(20, h * 0.09), "#e1e1ee", ["FOX", "MARIO", "PIKACHU", "KIRBY"][p])

def layout_side(frac):
    m = round(W * frac)
    o = ["viewbox 0 0 %d %d" % (W, H)]
    rect(o, 0, 0, W, H, "#0e0e18")
    title_h = 56
    text(o, 20, 40, 30, "#e1e1ee", "CHARACTER SELECT")
    pad = 10
    ph = (H - title_h - pad * 5) / 4
    for p in range(4):
        panel(o, pad, title_h + pad + p * (ph + pad), m - 2 * pad, ph, p, True)
    # mirrored right margin: stage / rules column (placeholder)
    rx = W - m + pad
    rect(o, rx, title_h + pad, m - 2 * pad, H - title_h - 2 * pad, "#15151f", "#5a5a78", 2)
    text(o, rx + 10, title_h + 40, 20, "#8282a0", "STAGE")
    for s in range(6):
        sy = title_h + 60 + s * ((H - title_h - 120) / 6)
        rect(o, rx + 10, sy, m - 2 * pad - 20, (H - title_h - 120) / 6 - 12, "#26263a", "#3a3a52", 1)
    text(o, rx + 10, H - 30, 16, "#8282a0", "RULES  /  START")
    w, h, cols, rows = grid(o, m, title_h, W - 2 * m, H - title_h - pad)
    label = f"margin {frac*100:.0f}% = {m}px each side   grid {cols}x{rows}   cell {w:.0f}x{h:.0f}px @1080p"
    text(o, W / 2 - 330, 40, 24, "#f0c030", label)
    return o, label

def layout_current():
    o = ["viewbox 0 0 %d %d" % (W, H)]
    rect(o, 0, 0, W, H, "#0e0e18")
    title_h = 56
    text(o, 20, 40, 30, "#e1e1ee", "CHARACTER SELECT")
    ph = H * 0.34
    sy = H - ph - 10
    strip = 50
    w, h, cols, rows = grid(o, 10, title_h, W - 20, sy - strip - title_h - 20)
    rect(o, 10, sy - strip - 10, W - 20, strip, "#15151f", "#5a5a78", 2)
    text(o, 20, sy - strip + 22, 20, "#8282a0", "STAGE STRIP")
    pw = (W - 50) / 4
    for p in range(4):
        panel(o, 10 + p * (pw + 10), sy, pw, ph, p, False)
    label = f"today's layout (panels at the bottom)   grid {cols}x{rows}   cell {w:.0f}x{h:.0f}px @1080p"
    text(o, W / 2 - 330, 40, 24, "#f0c030", label)
    return o, label

outs = []
jobs = [("current", layout_current())] + [(f"side_{int(f*100):02d}", layout_side(f)) for f in (0.10, 0.13, 0.16, 0.20)]
for name, (o, label) in jobs:
    mvg = f"/tmp/smashengine/css_mockup/{name}.mvg"
    png = f"/tmp/smashengine/css_mockup/{name}.png"
    open(mvg, "w").write("\n".join(o) + "\n")
    subprocess.run(["magick", "-size", f"{W}x{H}", "xc:#0e0e18", "-draw", f"@{mvg}", png], check=True)
    outs.append(png); print(label)
subprocess.run(["magick", "montage"] + outs + ["-font", FONT, "-tile", "2x3", "-geometry", "960x540+8+8", "-background", "#000", "/tmp/smashengine/css_mockup/all.png"], check=True)
