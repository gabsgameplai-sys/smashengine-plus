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
MW = round(W * FRAC)

def lattice(kind, size, th):
    t = math.radians(th)
    rot = lambda x, y: (x * math.cos(t) - y * math.sin(t), x * math.sin(t) + y * math.cos(t))
    if kind == "hex":
        R = size
        a1, a2 = rot(math.sqrt(3) * R, 0), rot(math.sqrt(3) * R / 2, 1.5 * R)
        verts = [rot(R * math.cos(math.radians(90 + 60 * k)), R * math.sin(math.radians(90 + 60 * k))) for k in range(6)]
    else:
        d = size
        a1, a2 = (d, 0.0), (d / 2, d / 2)
        verts = [(0, -d / 2), (d / 2, 0), (0, d / 2), (-d / 2, 0)]
    return a1, a2, verts

def cells(kind, size, th):
    a1, a2, verts = lattice(kind, size, th)
    cx, cy = MW + (W - MW) / 2, H / 2
    K = int(max(W, H) / size) + 6
    out = []
    for j in range(-K, K + 1):
        for i in range(-2 * K, 2 * K + 1):
            px = cx + i * a1[0] + j * a2[0]; py = cy + i * a1[1] + j * a2[1]
            vs = [(px + vx, py + vy) for vx, vy in verts]
            if max(x for x, _ in vs) < 0 or min(x for x, _ in vs) > W or max(y for _, y in vs) < 0 or min(y for _, y in vs) > H:
                continue
            full = all(MW + 6 <= x <= W - 2 and 2 <= y <= H - 2 for x, y in vs)
            out.append((j, i, px, py, full))
    return out, verts

def render(kind, th, name):
    lo, hi = 10.0, 300.0
    for _ in range(40):
        mid = (lo + hi) / 2
        if sum(c[4] for c in cells(kind, mid, th)[0]) >= N: lo = mid
        else: hi = mid
    size = lo
    cs, verts = cells(kind, size, th)
    cs.sort(key=lambda c: (c[0], c[1]))
    if kind == "diamond":
        cs.sort(key=lambda c: (round(c[3]), c[2]))
    tints = [c for c, n in SRC for _ in range(n)]
    o = ["viewbox 0 0 %d %d" % (W, H)]
    rect(o, 0, 0, W, H, "#0e0e18")
    s = 0.93
    k = 0
    placed = []
    for j, i, px, py, full in cs:
        pts = " ".join(f"{px + vx * s:.1f},{py + vy * s:.1f}" for vx, vy in verts)
        if full and k < N:
            sel = k == 40
            o.append(f"fill '{tints[k]}' stroke '{'#e8e8ff' if sel else '#15151f'}' stroke-width {3 if sel else 1} polygon {pts}")
            h = (size * 1.25) if kind == "hex" else size * 0.62
            top = py - (size * 0.62 if kind == "hex" else size * 0.28)
            figure(o, px, top, h, "#00000055")
            placed.append((px, py)); k += 1
        else:
            o.append(f"fill '#2c2c40' stroke '#44445e' stroke-width 1.5 polygon {pts}")
    r = size * (0.45 if kind == "hex" else 0.18)
    for p, kk in enumerate((40, 3, 77, 150)):
        px, py = placed[kk]
        o.append(f"fill '{PC[p]}' stroke '#000' stroke-width 2 circle {px + r:.0f},{py + r:.0f} {px + r + 9:.0f},{py + r:.0f}")
        text(o, px + r - 5, py + r + 6, 16, "#000", f"{p+1}")
    pad = 10
    ph = (H - pad * 5) / 4
    for p in range(4):
        panel(o, pad, pad + p * (ph + pad), MW - 2 * pad, ph, p, True)
    open(f"{name}.mvg", "w").write("\n".join(o) + "\n")
    subprocess.run(["magick", "-size", f"{W}x{H}", "xc:#0e0e18", "-draw", f"@{name}.mvg", f"{name}.png"], check=True)
    across = size if kind == "diamond" else math.sqrt(3) * size
    print(f"{name}: {'diamond' if kind == 'diamond' else 'R'} {size:.0f}px ({across:.0f}px across), placed {k}")

render("diamond", 0, "bleed_diamond")
render("hex", 10, "bleed_hex10")
render("hex", 18, "bleed_hex18")
