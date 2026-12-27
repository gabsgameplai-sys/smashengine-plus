import os
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = "/tmp/smashengine/css_mockup"
os.makedirs(OUT, exist_ok=True)
os.chdir(OUT)
import math, subprocess
src = open(os.path.join(HERE, "mock.py")).read().split("outs = []")[0]
m = {"__file__": os.path.join(HERE, "mock.py")}; exec(src, m)
W, H, N, SRC, PC = m["W"], m["H"], m["N"], m["SRC"], m["PC"]
rect, text, panel, figure = m["rect"], m["text"], m["panel"], m["figure"]
FRAC = 0.13

def cells_for(ax, ay, aw, ah, dw, dh):
    # diamonds dw wide, dh tall; rows every dh/2, odd rows offset dw/2
    out = []
    rows = int((ah - dh) / (dh / 2)) + 1
    for r in range(rows):
        off = dw / 2 if r % 2 else 0
        cols = int((aw - dw - off) / dw) + 1
        for c in range(cols):
            out.append((r, c, off + c * dw, r * dh / 2))
    # centre the field
    if not out: return []
    mx = max(x for _, _, x, _ in out) + dw; my = max(y for _, _, _, y in out) + dh
    ox, oy = ax + (aw - mx) / 2, ay + (ah - my) / 2
    return [(r, c, ox + x + dw / 2, oy + y + dh / 2) for r, c, x, y in out]

def layout(aspect, name):
    mw = round(W * FRAC)
    o = ["viewbox 0 0 %d %d" % (W, H)]
    rect(o, 0, 0, W, H, "#0e0e18")
    title_h, pad = 56, 10
    text(o, 20, 40, 30, "#e1e1ee", "CHARACTER SELECT")
    ph = (H - title_h - pad * 5) / 4
    for p in range(4):
        panel(o, pad, title_h + pad + p * (ph + pad), mw - 2 * pad, ph, p, True)
    rx = W - mw + pad
    rect(o, rx, title_h + pad, mw - 2 * pad, H - title_h - 2 * pad, "#15151f", "#5a5a78", 2)
    text(o, rx + 10, title_h + 40, 20, "#8282a0", "STAGE")
    for s in range(6):
        sy = title_h + 60 + s * ((H - title_h - 120) / 6)
        rect(o, rx + 10, sy, mw - 2 * pad - 20, (H - title_h - 120) / 6 - 12, "#26263a", "#3a3a52", 1)
    text(o, rx + 10, H - 30, 16, "#8282a0", "RULES  /  START")
    ax, ay, aw, ah = mw, title_h + 4, W - 2 * mw, H - title_h - pad - 4
    lo, hi = 10.0, 400.0
    for _ in range(40):
        mid = (lo + hi) / 2
        if len(cells_for(ax, ay, aw, ah, mid, mid / aspect)) >= N: lo = mid
        else: hi = mid
    dw = lo; dh = dw / aspect
    cells = cells_for(ax, ay, aw, ah, dw, dh)
    tints = [c for c, n in SRC for _ in range(n)]
    s = 0.92
    for k, (r, c, px, py) in enumerate(cells):
        pts = f"{px:.1f},{py - dh/2*s:.1f} {px + dw/2*s:.1f},{py:.1f} {px:.1f},{py + dh/2*s:.1f} {px - dw/2*s:.1f},{py:.1f}"
        if k >= N:
            o.append(f"fill '#14141e' stroke '#1c1c2a' stroke-width 1 polygon {pts}")
            continue
        sel = k == 40
        o.append(f"fill '{tints[k]}' stroke '{'#e8e8ff' if sel else '#15151f'}' stroke-width {3 if sel else 1} polygon {pts}")
        figure(o, px, py - dh * 0.28, dh * 0.62, "#00000055")
    for p, k in enumerate((40, 3, 77, 150)):
        _, _, px, py = cells[k]
        o.append(f"fill '{PC[p]}' stroke '#000' stroke-width 2 circle {px + dw*0.18:.0f},{py + dh*0.18:.0f} {px + dw*0.18 + 9:.0f},{py + dh*0.18:.0f}")
        text(o, px + dw * 0.18 - 5, py + dh * 0.18 + 6, 16, "#000", f"{p+1}")
    # the largest upright rectangle inside a diamond (half each diagonal): what a portrait gets
    label = f"diamond grid {name}   {dw:.0f}x{dh:.0f}px diamonds, portrait box {dw/2:.0f}x{dh/2:.0f}px @1080p"
    text(o, W / 2 - 380, 40, 22, "#f0c030", label)
    return o, label

outs = []
for aspect, nm, label in ((1.0, "diamond_square", "(squares at 45 deg)"), (1.4, "diamond_wide", "(wide 1.4:1)")):
    o, lab = layout(aspect, label)
    open(f"{nm}.mvg", "w").write("\n".join(o) + "\n")
    subprocess.run(["magick", "-size", f"{W}x{H}", "xc:#0e0e18", "-draw", f"@{nm}.mvg", f"{nm}.png"], check=True)
    print(lab)
