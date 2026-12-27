import os
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = "/tmp/smashengine/css_mockup"
os.makedirs(OUT, exist_ok=True)
os.chdir(OUT)
import math, subprocess, importlib.util
src = open(os.path.join(HERE, "mock.py")).read().split("outs = []")[0]
m = {"__file__": os.path.join(HERE, "mock.py")}; exec(src, m)
W, H, N, SRC, PC = m["W"], m["H"], m["N"], m["SRC"], m["PC"]
rect, text, panel, figure = m["rect"], m["text"], m["panel"], m["figure"]
FRAC = 0.13

def hexes(ax, ay, aw, ah, R, th):
    t = math.radians(th)
    rot = lambda x, y: (x * math.cos(t) - y * math.sin(t), x * math.sin(t) + y * math.cos(t))
    a1 = rot(math.sqrt(3) * R, 0); a2 = rot(math.sqrt(3) * R / 2, 1.5 * R)
    verts = [rot(R * math.cos(math.radians(90 + 60 * k)), R * math.sin(math.radians(90 + 60 * k))) for k in range(6)]
    cx, cy = ax + aw / 2, ay + ah / 2
    out = []
    K = int(max(aw, ah) / R) + 4
    for j in range(-K, K + 1):
        for i in range(-2 * K, 2 * K + 1):
            px = cx + i * a1[0] + j * a2[0]; py = cy + i * a1[1] + j * a2[1]
            if all(ax <= px + vx <= ax + aw and ay <= py + vy <= ay + ah for vx, vy in verts):
                out.append((py, px, j, i))
    return out, verts

def best(ax, ay, aw, ah, th):
    lo, hi = 5.0, 200.0
    for _ in range(40):
        mid = (lo + hi) / 2
        if len(hexes(ax, ay, aw, ah, mid, th)[0]) >= N: lo = mid
        else: hi = mid
    return lo

def layout(th, label_extra):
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
    ax, ay, aw, ah = mw, title_h, W - 2 * mw, H - title_h - pad
    R = best(ax, ay, aw, ah, th)
    cells, verts = hexes(ax, ay, aw, ah, R, th)
    # reading order along the lattice rows, trimmed to N, centred by dropping from both ends evenly
    if th == 30:   # flat-top: zigzag screen rows (a column pair shares a row)
        top = min(c[0] for c in cells)
        cells.sort(key=lambda c: (math.floor((c[0] - top) / (math.sqrt(3) * R) + 0.25), c[1]))
    else:
        cells.sort(key=lambda c: (c[2], c[3]))
    spare = cells[N:]
    cells = cells[:N]
    for (py, px, j, i) in spare:   # unused slots: faint, so the field stays a clean shape
        pts = " ".join(f"{px + vx * 0.93:.1f},{py + vy * 0.93:.1f}" for vx, vy in verts)
        o.append(f"fill '#14141e' stroke '#1c1c2a' stroke-width 1 polygon {pts}")
    tints = [c for c, n in SRC for _ in range(n)]
    s = 0.93
    for k, (py, px, j, i) in enumerate(cells):
        pts = " ".join(f"{px + vx * s:.1f},{py + vy * s:.1f}" for vx, vy in verts)
        sel = k == 40
        o.append(f"fill '{tints[k]}' stroke '{'#e8e8ff' if sel else '#15151f'}' stroke-width {3 if sel else 1} polygon {pts}")
        figure(o, px, py - R * 0.62, R * 1.25, "#00000055")
    # player cursors on a few cells
    for p, k in enumerate((40, 3, 77, 150)):
        py, px = cells[k][0], cells[k][1]
        o.append(f"fill '{PC[p]}' stroke '#000' stroke-width 2 circle {px + R*0.45:.0f},{py + R*0.45:.0f} {px + R*0.45 + R*0.2:.0f},{py + R*0.45:.0f}")
        text(o, px + R * 0.45 - R * 0.13, py + R * 0.45 + R * 0.1, R * 0.28, "#000", f"{p+1}")
    across = math.sqrt(3) * R * s
    label = f"hex grid, rotated {th}°   {label_extra}   R {R:.0f}px, {across:.0f}px across flats @1080p"
    text(o, W / 2 - 360, 40, 22, "#f0c030", label)
    return o, label

outs = []
for th, nm, ex in ((0, "hex_pointy", "(pointy-top)"), (30, "hex_flat", "(flat-top)"), (10, "hex_angled10", "(angled)"), (18, "hex_angled18", "(angled)")):
    o, label = layout(th, ex)
    mvg = f"/tmp/smashengine/css_mockup/{nm}.mvg"; png = f"/tmp/smashengine/css_mockup/{nm}.png"
    open(mvg, "w").write("\n".join(o) + "\n")
    subprocess.run(["magick", "-size", f"{W}x{H}", "xc:#0e0e18", "-draw", f"@{mvg}", png], check=True)
    outs.append(png); print(label)
