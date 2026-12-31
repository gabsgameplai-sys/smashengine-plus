#!/usr/bin/env python3
# tools/ult_fxblobs.py IMG BG PRED [minpx]  (effects round 7)
# Connected components of the effect pixels (|img - bg| > 90) of a frame that satisfy PRED, in 1920 x 1080 coordinates (either image is scaled to
# that): pixels, centroid, principal-axis angle, length and width (4 sigma). Tracks one particle kind across ticks (the S set's blue streaks:
# 214 px out at tick 390, 349 at 392; the crown's centroid and size) where ult_fxframes.py only counts the whole effect.
# PRED: blue (b-r>70, b>140), white (all>200), yellow (r>200, g>140, b<120), crown (r>200, g>130, r-b>50), red (r>180, g<110, b<110), any
# Frames are game data: they may be kept inside or outside the repo.
import subprocess, sys, math

def load(path):
    raw = subprocess.run(["magick", path, "-alpha", "off", "-resize", "1920x1080!", "-depth", "8", "rgb:-"], capture_output=True).stdout
    return raw

W, H = 1920, 1080

def main():
    img, bg, pred = sys.argv[1], sys.argv[2], sys.argv[3]
    minpx = int(sys.argv[4]) if len(sys.argv) > 4 else 150
    a, b = load(img), load(bg)
    step = 2
    gw, gh = W // step, H // step
    mask = bytearray(gw * gh)
    for y in range(0, H, step):
        for x in range(0, W, step):
            i = (y * W + x) * 3
            r, g, bl = a[i], a[i + 1], a[i + 2]
            d = abs(r - b[i]) + abs(g - b[i + 1]) + abs(bl - b[i + 2])
            if d < 90:
                continue
            ok = False
            if pred == "blue": ok = bl - r > 70 and bl > 140
            elif pred == "white": ok = r > 200 and g > 200 and bl > 200
            elif pred == "yellow": ok = r > 200 and g > 140 and bl < 120
            elif pred == "crown": ok = r > 200 and g > 130 and r - bl > 50
            elif pred == "red": ok = r > 180 and g < 110 and bl < 110
            else: ok = True
            if ok:
                mask[(y // step) * gw + x // step] = 1
    seen = bytearray(gw * gh)
    comps = []
    for s in range(gw * gh):
        if mask[s] and not seen[s]:
            st = [s]; seen[s] = 1; pts = []
            while st:
                c = st.pop(); pts.append(c)
                cx, cy = c % gw, c // gw
                for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1), (1, 1), (-1, -1), (1, -1), (-1, 1)):
                    nx, ny = cx + dx, cy + dy
                    if 0 <= nx < gw and 0 <= ny < gh:
                        n = ny * gw + nx
                        if mask[n] and not seen[n]:
                            seen[n] = 1; st.append(n)
            if len(pts) * step * step >= minpx:
                n = len(pts)
                mx = sum(p % gw for p in pts) / n * step; my = sum(p // gw for p in pts) / n * step
                sxx = sum((p % gw * step - mx) ** 2 for p in pts) / n
                syy = sum((p // gw * step - my) ** 2 for p in pts) / n
                sxy = sum((p % gw * step - mx) * (p // gw * step - my) for p in pts) / n
                ang = 0.5 * math.degrees(math.atan2(2 * sxy, sxx - syy))
                l1 = (sxx + syy) / 2 + math.sqrt(((sxx - syy) / 2) ** 2 + sxy ** 2)
                l2 = (sxx + syy) / 2 - math.sqrt(((sxx - syy) / 2) ** 2 + sxy ** 2)
                comps.append((n * step * step, mx, my, ang, 4 * math.sqrt(max(l1, 0)), 4 * math.sqrt(max(l2, 0))))
    comps.sort(reverse=True)
    for c in comps[:8]:
        print("px %6d at (%4.0f,%4.0f) angle %5.1f len %4.0f wid %4.0f" % c)

main()
