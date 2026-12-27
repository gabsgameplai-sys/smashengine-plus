#!/usr/bin/env python3
"""Per-region error of our frame against the game's frame of the same tick and camera (research/ultimate/graphics.md, 2026-12 pass).

usage: frame_regions.py DIR TICK[,TICK...] [--ours TAG] [--masks DIR2] [--per-tick]      (needs numpy and opencv)

DIR holds one tick's render set, all at the game's frame size (tools/sidebyside.py's frames; the game's stay in the cache):
  game_<T>.png    the game's frame
  fx_<T>.png      ours, the app's frame (--ours TAG reads <TAG>_<T>.png here instead: a changed build against the same masks)
  nofx_<T>.png    ours without effects ($SM_NO_FX)
  base_<T>.png    ours without effects and bloom ($SM_NO_FX, SM_BLOOM=0): what the masks below are differences of
  fonly_<T>.png   the fighters alone ($SM_FIGHTERS_ONLY, SM_BLOOM=0)
  noring_<T>.png  base without the stage's near sets, noland_<T>.png without its landscape sets ($SM_ULT_SKIPSETS)
  no_<part>_<T>.png  optional: base without one near set (or group) -> a row ring.<part> (these may overlap)
Regions (each pixel in one): hud (the game's HUD boxes, not measured), fx (ours' effect pixels), fighters, ring (the platforms and
their dressing), land (the backdrop's landscape), sky (the rest). Per region: pixel share, mean abs error in CIELAB (dE76 of the
3 px blurred frames) and of L alone, the signed mean dL / da / db (ours - game), L percentiles (5 / 50 / 95) of both, the share of
pixels at 250+ in any channel, and the edge energy ratio (mean Sobel magnitude of L, ours / game: under 1 = ours is softer).
The masks are ours: a region's number includes where the game's object sits elsewhere (pose, placement), so read it with the strip.
"""
import sys, os
import numpy as np, cv2

# the game's HUD in a two-player match, as shares of the frame (x0, y0, x1, y1): the damage panels with their move-name tags, the timer
HUD = ((0.18, 0.77, 0.39, 0.98), (0.58, 0.77, 0.78, 0.98), (0.85, 0.03, 0.99, 0.11))


def load(p, size=None):
    im = cv2.imread(p, cv2.IMREAD_COLOR)
    if im is None:
        sys.exit("frame_regions: no %s" % p)
    if size and (im.shape[1], im.shape[0]) != size:
        im = cv2.resize(im, size, interpolation=cv2.INTER_AREA)
    return im


def lab(im):
    return cv2.cvtColor(im.astype(np.float32) / 255.0, cv2.COLOR_BGR2Lab)


def diffmask(a, b, thr=10, grow=0):
    m = np.abs(a.astype(int) - b.astype(int)).sum(2) > thr
    if grow:
        m = cv2.dilate(m.astype(np.uint8), np.ones((grow, grow), np.uint8)) > 0
    return m


def regions(d, t, size):
    f = lambda n: load(os.path.join(d, "%s_%d.png" % (n, t)), size)
    base, fonly = f("base"), f("fonly")
    h, w = base.shape[:2]
    bg = fonly[2, 2].astype(int)
    fighters = cv2.dilate((np.abs(fonly.astype(int) - bg).sum(2) > 24).astype(np.uint8), np.ones((7, 7), np.uint8)) > 0
    fx = diffmask(f("fx"), f("nofx"), 12, 5)
    ring = diffmask(base, f("noring"), 10, 3)
    land = diffmask(f("noring"), f("noland"), 10, 0) | diffmask(base, f("noland"), 10, 0)
    hud = np.zeros((h, w), bool)
    for x0, y0, x1, y1 in HUD:
        hud[int(h * y0):int(h * y1), int(w * x0):int(w * x1)] = True
    out = {}
    taken = hud.copy()
    out["hud"] = hud
    for name, m in (("fx", fx), ("fighters", fighters), ("ring", ring), ("land", land)):
        out[name] = m & ~taken
        taken |= m
    out["sky"] = ~taken
    for p in sorted(os.listdir(d)):   # no_<part>_<T>.png: base without one of the near sets -> ring.<part>
        if p.startswith("no_") and p.endswith("_%d.png" % t):
            part = p[3:-len("_%d.png" % t)]
            out["ring." + part] = diffmask(base, load(os.path.join(d, p), size), 10, 0) & out["ring"]
    return out


def stats(g, o, m):
    if m.sum() < 200:
        return None
    gb, ob = cv2.GaussianBlur(g, (0, 0), 3), cv2.GaussianBlur(o, (0, 0), 3)
    gl, ol = lab(gb), lab(ob)
    d = (ol - gl)[m]
    de = np.sqrt((d ** 2).sum(1))
    gL, oL = lab(g)[..., 0], lab(o)[..., 0]
    sob = lambda L: np.hypot(cv2.Sobel(L, cv2.CV_32F, 1, 0), cv2.Sobel(L, cv2.CV_32F, 0, 1))
    inner = cv2.erode(m.astype(np.uint8), np.ones((5, 5), np.uint8)) > 0
    eg, eo = (sob(gL)[inner].mean(), sob(oL)[inner].mean()) if inner.sum() > 200 else (1.0, 1.0)
    pc = lambda L: np.percentile(L[m], (5, 50, 95))
    clip = lambda im: 100.0 * (im[m].max(1) >= 250).mean()
    return dict(share=100.0 * m.mean(), dE=de.mean(), aL=np.abs(d[:, 0]).mean(), dL=d[:, 0].mean(), da=d[:, 1].mean(), db=d[:, 2].mean(),
                gp=pc(gL), op=pc(oL), gclip=clip(g), oclip=clip(o), edge=eo / max(eg, 1e-6))


def main():
    a = [x for x in sys.argv[1:] if not x.startswith("--")]
    opt = lambda k, dflt=None: sys.argv[sys.argv.index(k) + 1] if k in sys.argv else dflt
    d, ticks = a[0], [int(x) for x in a[1].split(",")]
    tag, md = opt("--ours", "fx"), opt("--masks", a[0])
    acc = {}
    for t in ticks:
        g = load(os.path.join(d, "game_%d.png" % t))
        size = (g.shape[1], g.shape[0])
        o = load(os.path.join(d, "%s_%d.png" % (tag, t)), size)
        reg = regions(md, t, size)
        reg["frame"] = ~reg["hud"]
        names = ["frame", "sky", "land", "ring"] + sorted(k for k in reg if k.startswith("ring.")) + ["fighters", "fx"]
        for name in names:
            s = stats(g, o, reg[name])
            if s:
                acc.setdefault(name, []).append(s)
                if "--per-tick" in sys.argv:
                    print("t=%d %-8s share %5.1f%%  dE %5.2f  |dL| %5.2f  dL %+6.2f da %+6.2f db %+6.2f  L game %s ours %s  clip %4.1f/%4.1f%%  edge %.2f"
                          % (t, name, s["share"], s["dE"], s["aL"], s["dL"], s["da"], s["db"], np.round(s["gp"], 0), np.round(s["op"], 0), s["gclip"], s["oclip"], s["edge"]))
    print("mean over ticks %s, ours = %s" % (ticks, tag))
    print("region        share   dE76  |dL|    dL     da     db   L5/50/95 game      ours          clip%% g/o  edge o/g  weight")
    for name in names:
        if name not in acc:
            continue
        m = lambda k: np.mean([s[k] for s in acc[name]], axis=0)
        gp, op = m("gp"), m("op")
        print("%-12s %5.1f%%  %5.2f %5.2f %+6.2f %+6.2f %+6.2f   %3.0f/%3.0f/%3.0f     %3.0f/%3.0f/%3.0f   %4.1f/%4.1f   %.2f    %.2f"
              % (name, m("share"), m("dE"), m("aL"), m("dL"), m("da"), m("db"), gp[0], gp[1], gp[2], op[0], op[1], op[2], m("gclip"), m("oclip"), m("edge"),
                 m("share") * m("dE") / 100.0))


if __name__ == "__main__":
    main()
