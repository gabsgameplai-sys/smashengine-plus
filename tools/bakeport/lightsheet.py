#!/usr/bin/env python3
"""The portrait light's comparison sheets and measures (research/ui/baked_portraits.md "Smash 4 and Ultimate against
their renders"; driven by tools/portraitlight.sh).

    lightsheet.py --dump DIR --look NAME [--look NAME ...] --out DIR [--games sm4sh,ultimate] [--ref NAME]

DIR holds portraitbake --dump-lean's pictures: <game>_<id>_c0_official.png (the game's own render, read from the
user's files at run time) and <game>_<id>_c0_look_<NAME>.png (the bake composited under look file NAME, as the app
does). For each game, out/<game>_sheet.png: a column per fighter, a row per look and the official render last, each
figure fitted to the same box (its alpha's bounds, the same height) on a neutral grey; out/measures.tsv: per look,
game and fighter, the measures of the composite and of the render on their own masks; out/summary.txt: the gaps per
measure, per game (the means over the fighters) and the tone fits across the set.

The measures (OKLab, the opaque pixels, each figure scaled to 512 px tall): lightness mean / standard deviation /
10th / 50th / 90th percentiles, chroma mean, the share of highlights (L > 0.9) and of deep shadow (L < 0.3), the main
colour (the render's commonest hue of the strongly coloured pixels: the lightness and chroma of each picture's
pixels of that hue), the skin (pixels in the skin hues: their lightness, chroma and hue), the shading contrast (the
lightness spread inside the main colour, which the albedo alone doesn't give) and the silhouette's rim (the mean
lightness in a band 1.5% of the height wide inside the edge, minus the interior's).
Needs Pillow and numpy. Writes outside the repo or into it (the renders are the user's game data).
"""
import argparse
import math
import os
import sys

import numpy as np
from PIL import Image, ImageDraw

GREY = (128, 128, 128)
HUMAN = ("mario", "link", "luigi", "ness", "captain_falcon")   # the twelve with skin to judge (faces, arms)
TWELVE = ["mario", "donkey_kong", "link", "samus", "yoshi", "kirby", "fox", "pikachu", "luigi", "ness",
          "captain_falcon", "jigglypuff"]


def srgb_to_lin(c):
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def oklab(rgb):
    """rgb: (..., 3) sRGB 0..1 -> (..., 3) OKLab."""
    l = srgb_to_lin(rgb)
    m1 = np.array([[0.4122214708, 0.5363325363, 0.0514459929], [0.2119034982, 0.6806995451, 0.1073969566],
                   [0.0883024619, 0.2817188376, 0.6299787005]])
    m2 = np.array([[0.2104542553, 0.7936177850, -0.0040720468], [1.9779984951, -2.4285922050, 0.4505937099],
                   [0.0259040371, 0.7827717662, -0.8086757660]])
    lms = np.cbrt(np.maximum(l @ m1.T, 0.0))
    return lms @ m2.T


def load_fig(path, height=512):
    """The figure cropped to its alpha's bounds, scaled to `height` px tall (RGBA)."""
    im = Image.open(path).convert("RGBA")
    bb = im.getchannel("A").point(lambda a: 255 if a > 8 else 0).getbbox()
    if not bb:
        return None
    im = im.crop(bb)
    w = max(1, round(im.width * height / im.height))
    return im.resize((w, height), Image.LANCZOS)


def erode(mask, r):
    m = mask.copy()
    for _ in range(r):
        n = m.copy()
        n[1:, :] &= m[:-1, :]
        n[:-1, :] &= m[1:, :]
        n[:, 1:] &= m[:, :-1]
        n[:, :-1] &= m[:, 1:]
        m = n
    return m


def hue_deg(lab):
    return (np.degrees(np.arctan2(lab[..., 2], lab[..., 1])) + 360.0) % 360.0


SKIN_HUE = (25.0, 85.0)   # OKLab hue of skin tones (pale peach to tan)


def measure(fig, main_hue=None):
    a = np.asarray(fig).astype(np.float64) / 255.0
    mask = a[..., 3] > 0.5
    lab = oklab(a[..., :3])
    L, C, H = lab[..., 0], np.hypot(lab[..., 1], lab[..., 2]), hue_deg(lab)
    Lm, Cm, Hm = L[mask], C[mask], H[mask]
    out = {
        "L": Lm.mean(), "Lsd": Lm.std(), "L10": np.percentile(Lm, 10), "L50": np.percentile(Lm, 50),
        "L90": np.percentile(Lm, 90), "C": Cm.mean(), "hi": (Lm > 0.9).mean(), "lo": (Lm < 0.3).mean(),
    }
    # the main colour: the commonest 20-degree hue bin among the strongly coloured pixels (the render's, if given)
    strong = Cm > 0.08
    if main_hue is None:
        hist, _ = np.histogram(Hm[strong], bins=18, range=(0, 360))
        main_hue = (np.argmax(hist) + 0.5) * 20.0 if strong.any() else 0.0
    d = np.abs((Hm - main_hue + 180.0) % 360.0 - 180.0)
    sel = strong & (d < 15.0)
    out["main_hue"] = main_hue
    out["main_L"] = Lm[sel].mean() if sel.sum() > 50 else float("nan")
    out["main_C"] = Cm[sel].mean() if sel.sum() > 50 else float("nan")
    out["shade"] = Lm[sel].std() if sel.sum() > 50 else float("nan")
    sk = (Hm > SKIN_HUE[0]) & (Hm < SKIN_HUE[1]) & (Cm > 0.025) & (Cm < 0.16) & (Lm > 0.45)
    out["skin_n"] = sk.mean()
    out["skin_L"] = Lm[sk].mean() if sk.sum() > 200 else float("nan")
    out["skin_C"] = Cm[sk].mean() if sk.sum() > 200 else float("nan")
    out["skin_H"] = Hm[sk].mean() if sk.sum() > 200 else float("nan")
    band = max(2, round(fig.height * 0.015))
    inner = erode(mask, band)
    ring = mask & ~inner
    out["rim"] = (L[ring].mean() - L[inner].mean()) if inner.any() and ring.any() else float("nan")
    return out, main_hue, Lm, Cm


KEYS = ["L", "Lsd", "L10", "L50", "L90", "C", "hi", "lo", "main_L", "main_C", "shade", "skin_L", "skin_C", "skin_H", "rim"]


def tile(fig, w, h, pad=8):
    t = Image.new("RGB", (w, h), GREY)
    if fig is None:
        return t
    f = fig.copy()
    f.thumbnail((w - 2 * pad, h - 2 * pad), Image.LANCZOS)
    t.paste(f, ((w - f.width) // 2, h - pad - f.height), f)
    return t


def fit_tone(bl, ol):
    """Across the set: the lightness mapping baked -> official as quantiles, and a fit of an exposure (in linear) and
    a contrast about mid grey (in L) to it."""
    qs = np.linspace(0.05, 0.95, 19)
    b, o = np.quantile(bl, qs), np.quantile(ol, qs)
    best = None
    for ex in np.linspace(0.6, 2.0, 57):
        # L ~ cbrt(Y): an exposure x scales L by ex ** (1/3)
        bb = b * ex ** (1.0 / 3.0)
        for ct in np.linspace(0.7, 1.8, 45):
            pred = 0.5 + (bb - 0.5) * ct
            err = float(np.mean((pred - o) ** 2))
            if best is None or err < best[0]:
                best = (err, ex, ct)
    return qs, b, o, best


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dump", required=True)
    ap.add_argument("--look", action="append", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--games", default="sm4sh,ultimate")
    ap.add_argument("--fighters", default=",".join(TWELVE))
    ap.add_argument("--tile", default="200x240", help="a figure's box on the sheets, WxH")
    ap.add_argument("--lineup", action="append", default=[], help="NAME=PNG: the look studio's lineup under look NAME")
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    games = args.games.split(",")
    fighters = args.fighters.split(",")
    tsv = open(os.path.join(args.out, "measures.tsv"), "w")
    tsv.write("look\tgame\tfighter\t" + "\t".join(KEYS) + "\t" + "\t".join("off_" + k for k in KEYS) + "\n")
    summary = []
    TW, TH = (int(v) for v in args.tile.split("x"))
    for g in games:
        rows = args.look + ["official"]
        sheet = Image.new("RGB", (120 + TW * len(fighters), 24 + TH * len(rows)), (40, 40, 40))
        dr = ImageDraw.Draw(sheet)
        for j, f in enumerate(fighters):
            dr.text((120 + j * TW + 6, 6), f, fill=(230, 230, 230))
        for i, r in enumerate(rows):
            dr.text((6, 24 + i * TH + TH // 2), r, fill=(230, 230, 230))
        offs = {}
        per = {lk: [] for lk in args.look}
        pooled = {lk: ([], [], [], []) for lk in args.look}
        for j, f in enumerate(fighters):
            op = os.path.join(args.dump, f"{g}_{f}_c0_official.png")
            of = load_fig(op) if os.path.exists(op) else None
            sheet.paste(tile(of, TW, TH), (120 + j * TW, 24 + len(args.look) * TH))
            om = None
            if of is not None:
                om, mh, oL, oC = measure(of)
                offs[f] = (om, mh, oL, oC)
            for i, lk in enumerate(args.look):
                bp = os.path.join(args.dump, f"{g}_{f}_c0_look_{lk}.png")
                bf = load_fig(bp) if os.path.exists(bp) else None
                sheet.paste(tile(bf, TW, TH), (120 + j * TW, 24 + i * TH))
                if bf is None or om is None:
                    continue
                bm, _, bL, bC = measure(bf, offs[f][1])
                per[lk].append((f, bm, om))
                pooled[lk][0].append(bL)
                pooled[lk][1].append(offs[f][2])
                pooled[lk][2].append(bC)
                pooled[lk][3].append(offs[f][3])
                tsv.write(f"{lk}\t{g}\t{f}\t" + "\t".join(f"{bm[k]:.4f}" for k in KEYS) + "\t"
                          + "\t".join(f"{om[k]:.4f}" for k in KEYS) + "\n")
        sheet.save(os.path.join(args.out, f"{g}_sheet.png"))
        summary.append(f"== {g} ({len(fighters)} fighters; means over those with both pictures; official last)")
        summary.append("look".ljust(16) + "".join(k.rjust(8) for k in KEYS))
        for lk in args.look:
            if not per[lk]:
                continue
            vals = [np.nanmean([b[k] for _, b, _ in per[lk]]) for k in KEYS]
            summary.append(lk[:15].ljust(16) + "".join(f"{v:8.3f}" for v in vals))
        if per[args.look[0]]:
            vals = [np.nanmean([o[k] for _, _, o in per[args.look[0]]]) for k in KEYS]
            summary.append("official".ljust(16) + "".join(f"{v:8.3f}" for v in vals))
        for lk in args.look:
            if not per[lk]:
                continue
            # the distance: the mean absolute gap per fighter on the main measures, and the pooled tone fit
            gap = {k: np.nanmean([abs(b[k] - o[k]) for _, b, o in per[lk]]) for k in KEYS}
            score = gap["L"] + gap["Lsd"] + gap["C"] + 0.5 * (gap["main_L"] + gap["main_C"] + gap["skin_L"] + gap["skin_C"])
            qs, bq, oq, best = fit_tone(np.concatenate(pooled[lk][0]), np.concatenate(pooled[lk][1]))
            summary.append(f"  {lk}: |gap| L {gap['L']:.3f} Lsd {gap['Lsd']:.3f} C {gap['C']:.3f} main L/C {gap['main_L']:.3f}/"
                           f"{gap['main_C']:.3f} skin L/C {gap['skin_L']:.3f}/{gap['skin_C']:.3f} rim {gap['rim']:.3f}"
                           f"  score {score:.4f}")
            summary.append(f"    tone fit to the renders: exposure x{best[1]:.2f}, contrast x{best[2]:.2f} about L 0.5"
                           f" (rms {math.sqrt(best[0]):.3f}); L quantiles 10/50/90 baked {bq[1]:.2f}/{bq[9]:.2f}/{bq[17]:.2f}"
                           f" official {oq[1]:.2f}/{oq[9]:.2f}/{oq[17]:.2f}")
            cr = np.nanmean([o["C"] / b["C"] for _, b, o in per[lk] if b["C"] > 0])
            bL, oL = np.concatenate(pooled[lk][0]), np.concatenate(pooled[lk][1])
            bC, oC = np.concatenate(pooled[lk][2]), np.concatenate(pooled[lk][3])
            bands = [(0.0, 0.4), (0.4, 0.6), (0.6, 0.8), (0.8, 1.01)]
            cb = []
            for lo, hi in bands:
                b_, o_ = bC[(bL >= lo) & (bL < hi)], oC[(oL >= lo) & (oL < hi)]
                cb.append(f"L {lo:.1f}-{min(hi, 1):.1f}: share {len(b_) / len(bL):.2f}/{len(o_) / len(oL):.2f}"
                          f" C {b_.mean() if len(b_) else 0:.3f}/{o_.mean() if len(o_) else 0:.3f}")
            summary.append(f"    chroma official / baked: x{cr:.2f}; by lightness (baked/official): " + "; ".join(cb))
            # the pooled distance: the set's lightness and chroma distributions (1-Wasserstein, by quantiles) and the
            # chroma per lightness band, the poses' differences averaged out over the twelve
            q = np.linspace(0.005, 0.995, 100)
            wl = float(np.mean(np.abs(np.quantile(bL, q) - np.quantile(oL, q))))
            wc = float(np.mean(np.abs(np.quantile(bC, q) - np.quantile(oC, q))))
            band_gap = []
            for lo, hi in bands:
                b_, o_ = bC[(bL >= lo) & (bL < hi)], oC[(oL >= lo) & (oL < hi)]
                if len(b_) and len(o_):
                    band_gap.append(abs(b_.mean() - o_.mean()))
            wb = float(np.mean(band_gap)) if band_gap else 0.0
            summary.append(f"    pooled distance {wl + 2 * wc + 2 * wb:.4f}: W1(L) {wl:.4f}, W1(C) {wc:.4f}, chroma by band {wb:.4f}")
            hs = [(b, o) for f, b, o in per[lk] if f in HUMAN and not math.isnan(b["skin_H"]) and not math.isnan(o["skin_H"])]
            if hs:
                summary.append("    the skin (" + ", ".join(f for f, _, _ in per[lk] if f in HUMAN) + "), baked/official: "
                               + ", ".join(f"{k} {np.mean([b[k] for b, _ in hs]):.3f}/{np.mean([o[k] for _, o in hs]):.3f}"
                                           for k in ("skin_L", "skin_C", "skin_H")))
    tsv.close()
    if len(args.lineup) > 1:   # each game's row of the lineup against the first look's (a fifth of the height each)
        names = [x.split("=", 1) for x in args.lineup]
        ref = np.asarray(Image.open(names[0][1]).convert("RGB")).astype(np.int16)
        lines = []
        for n, p in names[1:]:
            im = np.asarray(Image.open(p).convert("RGB")).astype(np.int16)
            if im.shape != ref.shape:
                lines.append(f"{n}: a different size from {names[0][0]}")
                continue
            d = np.abs(im - ref).max(axis=2) > 2
            h = d.shape[0]
            rows = [d[h * k // 5:h * (k + 1) // 5].mean() for k in range(5)]
            lines.append(f"{n} against {names[0][0]}: pixels differing (> 2/255) per row: " + ", ".join(
                f"{g} {100 * r:.2f}%" for g, r in zip(["ssb64", "melee", "brawl", "sm4sh", "ultimate"], rows)))
        with open(os.path.join(args.out, "lineup_rows.txt"), "w") as fo:
            fo.write("\n".join(lines) + "\n")
        summary += lines
    with open(os.path.join(args.out, "summary.txt"), "w") as fo:
        fo.write("\n".join(summary) + "\n")
    print("\n".join(summary))


if __name__ == "__main__":
    sys.exit(main())
