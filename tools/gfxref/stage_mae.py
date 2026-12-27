"""Background MAE of a stage render against Eden's frame (research/ultimate/graphics.md rounds 8-13).
usage: stage_mae.py REF.png OURS.png OURS_FIGHTERS_ONLY.png [x0,y0,x1,y1 region] [--grid]
Blur 3 px, rows 60-820 (the HUD below), outside the fighters (the fighters-only render's difference from its background), both at 1920 x 1080.
With a region the MAE is taken inside it only (e.g. the pool 60,830,470,950, rows outside 60-820 allowed); --grid prints a 6 x 4 grid of the signed error."""
import sys, numpy as np, cv2


def load(p):
    im = cv2.imread(p, cv2.IMREAD_COLOR)
    return cv2.resize(im, (1920, 1080), interpolation=cv2.INTER_AREA)


ref, ours, only = (load(sys.argv[i]) for i in (1, 2, 3))
region = None
for a in sys.argv[4:]:
    if a[0].isdigit():
        region = [int(v) for v in a.split(',')]
bg = only[2, 2].astype(int)
fm = np.abs(only.astype(int) - bg).sum(2) > 24
fm = cv2.dilate(fm.astype(np.uint8), np.ones((9, 9), np.uint8)) > 0
r = cv2.GaussianBlur(ref, (0, 0), 3).astype(float)
o = cv2.GaussianBlur(ours, (0, 0), 3).astype(float)
ok = ~fm
if region:
    x0, y0, x1, y1 = region
    sel = np.zeros_like(ok); sel[y0:y1, x0:x1] = True
else:
    sel = np.zeros_like(ok); sel[60:820] = True
ok &= sel
d = o - r
print('MAE %.2f  signed(B,G,R) %s' % (np.abs(d)[ok].mean(), np.round(d[ok].mean(0), 1)))
if '--grid' in sys.argv:
    for gy in range(4):
        row = []
        for gx in range(6):
            y0, y1 = 60 + gy * 190, 60 + (gy + 1) * 190
            x0, x1 = gx * 320, (gx + 1) * 320
            m = ok[y0:y1, x0:x1]
            row.append('%+5.0f/%3.0f' % (d[y0:y1, x0:x1][m].mean(), np.abs(d[y0:y1, x0:x1])[m].mean()) if m.sum() > 500 else '   -   ')
        print(' '.join(row))
