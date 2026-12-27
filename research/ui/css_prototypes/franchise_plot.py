import os
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = "/tmp/smashengine/franchise"
os.makedirs(OUT, exist_ok=True)
os.chdir(OUT)
import json, math, subprocess
rows = json.load(open("rows.json"))
W, H = 1920, 1200
L, R, T, B = 110, 170, 70, 90
FONT = "/System/Library/Fonts/SFNS.ttf"
X = lambda p: L + p / 100 * (W - L - R)
Y = lambda n: H - B - n / 100 * (H - T - B)
o = []
o.append(f"fill '#0e0e18' rectangle 0,0 {W},{H}")
for q in range(0, 101, 25):
    o.append(f"stroke '#2a2a3c' stroke-width 1 line {X(q):.0f},{T} {X(q):.0f},{H-B}")
    o.append(f"stroke '#2a2a3c' stroke-width 1 line {L},{Y(q):.0f} {W-R},{Y(q):.0f}")
    o.append(f"stroke none fill '#8282a0' font '{FONT}' font-size 18 text {X(q)-10:.0f},{H-B+28} '{q}'")
    o.append(f"stroke none fill '#8282a0' font '{FONT}' font-size 18 text {L-45},{Y(q)+6:.0f} '{q}'")
o.append(f"stroke none fill '#e1e1ee' font '{FONT}' font-size 24 text {W/2-200},{H-25} 'RELATIVE POPULARITY  (log reach)  -->'")
o.append(f"stroke none fill '#e1e1ee' font '{FONT}' font-size 24 text 20,40 'RELEVANCE TO NINTENDO  (ownership, platform history, Smash seniority)'")
placed = []
for k, p, n, v, m in sorted(rows, key=lambda r: -(r[3] + r[4])):
    c = v + m
    r = 6 + 5 * math.sqrt(c)
    x, y = X(p), Y(n)
    col = "#e8b04088" if v else "#5aa0e888"
    edge = "#f0c060" if v else "#7ab8f0"
    o.append(f"fill '{col}' stroke '{edge}' stroke-width 1.5 circle {x:.1f},{y:.1f} {x+r:.1f},{y:.1f}")
    label = k.replace("'", "\\'") + f" {c}"
    # nudge labels down until they don't overlap earlier ones
    lx, ly = x + r + 4, y + 6
    w = 9.5 * len(label)
    for _ in range(12):
        if all(not (abs(ly - py) < 17 and lx < px + pw and px < lx + w) for px, py, pw in placed): break
        ly += 17
    placed.append((lx, ly, w))
    o.append(f"stroke none fill '#e1e1ee' font '{FONT}' font-size 16 text {lx:.0f},{ly:.0f} '{label}'")
o.append(f"fill '#e8b04088' stroke '#f0c060' circle {L+620},{Y(60):.0f} {L+630},{Y(60):.0f}")
o.append(f"stroke none fill '#e1e1ee' font '{FONT}' font-size 18 text {L+640},{Y(60)+6:.0f} 'franchise with a vanilla fighter'")
o.append(f"fill '#5aa0e888' stroke '#7ab8f0' circle {L+620},{Y(60)+30:.0f} {L+630},{Y(60)+30:.0f}")
o.append(f"stroke none fill '#e1e1ee' font '{FONT}' font-size 18 text {L+640},{Y(60)+36:.0f} 'mod-only franchise'")
o.append(f"stroke none fill '#8282a0' font '{FONT}' font-size 16 text {L+610},{Y(60)+64:.0f} 'bubble area = characters (vanilla + mods)'")
open("plot.mvg", "w").write("\n".join(o) + "\n")
subprocess.run(["magick", "-size", f"{W}x{H}", "xc:#0e0e18", "-draw", "@plot.mvg", "franchise_map.png"], check=True)
