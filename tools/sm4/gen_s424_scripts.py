#!/usr/bin/env python3
"""gen_s424_scripts.py (S4-24): writes the Cemu recordings of the fighter-spawned articles: Duck Hunt's can / clay / gunman, Link's and Toon
Link's arrow, boomerang, bomb and clawshot, as inputs-only scenarios tests/sm4sh/sp_<fighter>_<move>_<variant>.txt.

The fighter dashes to a stand-off from an idle Fox (the sim's dash, which the S4-8 recordings equal, sizes it: a release tick per gap), waits for
the brake and uses the move. `--build DIR` is the sim build (default SM4_BUILD or ROOT/build); the tests are written to tests/sm4sh.
"""
import json
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BUILD = os.environ.get("SM4_BUILD", os.path.join(ROOT, "build"))
TR = os.environ.get("SM_TRACES", os.path.join(ROOT, "build-sim")) + "/sm4sh/"
SCR = os.environ.get("SM4_OUT", "/tmp/smashengine/s424") + "/gen"
FOX_X = 60.0
TRACE = {"link": "movement_link", "toonlink": "movement_toonlink", "duckhunt": "nrm_duckhunt_smash"}

HEAD = """# {desc}
#   probes/cemu/run_probe.py --systrace auto tests/sm4sh/{name}.txt out.jsonl --ticks {ticks}
fighters {fighter} fox
stage end
items off
dummy 1

"""


def stop_x(fighter, release):
    """Where a dash held from 300 to `release` leaves the fighter (the sim)."""
    os.makedirs(SCR, exist_ok=True)
    p = SCR + "/size.txt"
    with open(p, "w") as f:
        f.write("fighters %s fox\nstage end\nitems off\ndummy 1\n\n300 0 - 1 0\n%d 0 - 0 0\n" % (fighter, release))
    out = SCR + "/size.jsonl"
    subprocess.run([BUILD + "/sm4shsim", "--inputs", p, "--trace", TR + TRACE[fighter] + ".jsonl", "--out", out, "--ticks", str(release + 90)],
                   capture_output=True, text=True)
    rows = [json.loads(line) for line in open(out)]
    return rows[-1]["fighters"][0]["pos"][0]


_MEMO = {}


def release_for(fighter, gap):
    """The release tick whose stop leaves the gap nearest `gap` (the stop is monotone in the release: a bisection)."""
    def d(r):
        if (fighter, r) not in _MEMO:
            _MEMO[(fighter, r)] = FOX_X - stop_x(fighter, r)
        return _MEMO[(fighter, r)]
    lo, hi = 302, 380   # gap(lo) large, gap(hi) small
    while hi - lo > 1:
        mid = (lo + hi) // 2
        if d(mid) > gap:
            lo = mid
        else:
            hi = mid
    return lo if abs(d(lo) - gap) <= abs(d(hi) - gap) else hi


def script(fighter, name, desc, ticks, lines, gap=None):
    """lines: (offset, button, sx, sy) relative to the move's start tick, `start` is 300 (no dash) or the release + 50."""
    if gap is None:
        start, pre = 300, ""
    else:
        r = release_for(fighter, gap)
        start, pre = r + 50, "300 0 - 1 0\n%d 0 - 0 0\n" % r
    body = pre
    for off, b, sx, sy in lines:
        body += "%d 0 %s %s %s\n" % (start + off, b, sx, sy)
    with open(os.path.join(ROOT, "tests/sm4sh", name + ".txt"), "w") as f:
        f.write(HEAD.format(desc=desc, name=name, ticks=ticks, fighter=fighter) + body)
    return name


def main():
    made = []
    B = lambda off, sx=0, sy=0: (off, "B", sx, sy)
    R = lambda off: (off, "-", 0, 0)
    for fg, n in (("duckhunt", "Duck Hunt"),):
        p = "sp_%s_" % fg
        made += [
            script(fg, p + "n_throw", "%s throws the can (B) at spawn and lets it fall." % n, 560, [B(0), R(1)]),
            script(fg, p + "n_shoot_a", "%s throws the can and shoots it (B again) 20 ticks later." % n, 560, [B(0), R(1), B(20), R(21)]),
            script(fg, p + "n_shoot_b", "%s throws the can and shoots it (B again) 45 ticks later." % n, 580, [B(0), R(1), B(45), R(46)]),
            script(fg, p + "n_hit_near", "%s dashes to 25 from Fox, throws the can and shoots it 25 ticks later." % n, 640, [B(0), R(1), B(25), R(26)], 25),
            script(fg, p + "n_hit_mid", "%s dashes to 55 from Fox, throws the can and shoots it 30 ticks later." % n, 640, [B(0), R(1), B(30), R(31)], 55),
            script(fg, p + "n_air", "%s jumps, throws the can in the air and shoots it 25 ticks later." % n, 620,
                   [(0, "X", 0, 0), (2, "-", 0, 0), B(14), R(15), B(40), R(41)]),
            script(fg, p + "s_miss", "%s uses Clay Shooting (B forward) at spawn." % n, 600, [B(0, 1, 0), R(1)]),
            script(fg, p + "s_hit_near", "%s dashes to 25 from Fox and uses Clay Shooting." % n, 640, [B(0, 1, 0), R(1)], 25),
            script(fg, p + "s_hit_mid", "%s dashes to 55 from Fox and uses Clay Shooting." % n, 640, [B(0, 1, 0), R(1)], 55),
            script(fg, p + "s_air", "%s jumps and uses Clay Shooting in the air." % n, 620, [(0, "X", 0, 0), (2, "-", 0, 0), B(14, 1, 0), R(15)]),
            script(fg, p + "lw_miss", "%s calls the Wild Gunman (B down) at spawn." % n, 640, [B(0, 0, -1), R(1)]),
            script(fg, p + "lw_hit_near", "%s dashes to 30 from Fox and calls the Wild Gunman." % n, 700, [B(0, 0, -1), R(1)], 30),
            script(fg, p + "lw_hit_far", "%s dashes to 60 from Fox and calls the Wild Gunman." % n, 700, [B(0, 0, -1), R(1)], 60),
            script(fg, p + "hi_miss", "%s uses Duck Jump (B up) at spawn." % n, 560, [B(0, 0, 1), R(1)]),
        ]
    for fg, n in (("link", "Link"), ("toonlink", "Toon Link")):
        p = "sp_%s_" % fg
        made += [
            script(fg, p + "n_tap", "%s taps B at spawn (the bow's quick shot)." % n, 560, [B(0), R(4)]),
            script(fg, p + "n_charge", "%s holds B 45 ticks at spawn (the charged arrow)." % n, 640, [B(0), R(45)]),
            script(fg, p + "n_hit_near", "%s dashes to 30 from Fox and taps B." % n, 640, [B(0), R(4)], 30),
            script(fg, p + "n_hit_mid", "%s dashes to 70 from Fox and holds B 30 ticks." % n, 660, [B(0), R(30)], 70),
            script(fg, p + "n_air", "%s jumps and taps B in the air." % n, 600, [(0, "X", 0, 0), (2, "-", 0, 0), B(14), R(18)]),
            script(fg, p + "s_miss", "%s throws the boomerang (B forward) at spawn." % n, 700, [B(0, 1, 0), R(1)]),
            script(fg, p + "s_hit_near", "%s dashes to 35 from Fox and throws the boomerang." % n, 700, [B(0, 1, 0), R(1)], 35),
            script(fg, p + "s_hit_mid", "%s dashes to 70 from Fox and throws the boomerang." % n, 720, [B(0, 1, 0), R(1)], 70),
            script(fg, p + "s_air", "%s jumps and throws the boomerang in the air." % n, 680, [(0, "X", 0, 0), (2, "-", 0, 0), B(14, 1, 0), R(15)]),
            script(fg, p + "lw_pull", "%s pulls a bomb (B down) at spawn and lets it be." % n, 700, [B(0, 0, -1), R(1)]),
            script(fg, p + "lw_throw_hit", "%s dashes to 35 from Fox, pulls a bomb and throws it (A) 30 ticks later." % n, 760,
                   [B(0, 0, -1), R(1), (30, "A", 0, 0), R(31)], 35),
            script(fg, p + "lw_air", "%s jumps and pulls a bomb in the air." % n, 680, [(0, "X", 0, 0), (2, "-", 0, 0), B(14, 0, -1), R(15)]),
            script(fg, p + "z_miss", "%s grabs (Z) at spawn: the grapple's flight." % n, 620, [(0, "Z", 0, 0), R(1)]),
            script(fg, p + "z_hit", "%s dashes to 25 from Fox and grabs (Z)." % n, 700, [(0, "Z", 0, 0), R(1)], 25),
            script(fg, p + "z_air", "%s jumps and grabs (Z) in the air." % n, 640, [(0, "X", 0, 0), (2, "-", 0, 0), (14, "Z", 0, 0), R(15)]),
        ]
    print("\n".join(made))


if __name__ == "__main__":
    main()
