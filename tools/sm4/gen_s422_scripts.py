#!/usr/bin/env python3
"""gen_s422_scripts.py : the S4-22 Cemu recordings (grab holds, capture motions, knockdown inputs), written to tests/sm4sh/.

  nrm_hold_*   Mario / Marth grabs a victim and the hold runs out by itself (no pummel): the victim's percent and weight decide the time
               (Mario on Fox at 0 / 50 / 100 / 150 percent, Jigglypuff and Bowser at 0 and 100, Marth on Fox at 100), and two scripts where
               the victim mashes (stick, buttons). The grab is the stand-off of tools/sm4/smnrm (nrm_<f>_grab) cut after the grab's press.
  nrm_kd_*     the knockdown: Roy's up smash (face down: Fox lands at tick 507) and Marth's up tilt (face up, lands at 444) on an idle Fox
               whose pad is then scripted: tech in place / to either side with the shield press 1..10 ticks before the floor, get-up
               options in the lying statuses (stick up / left / right, A, jump, shield, a press during DownBound) and the tumble's own
               options (jump, aerial, air dodge in DamageFall).
  nrm_thr_*    the throw's rate by weight: Mario's grab of Fox at 100 percent.
Record in one batch (one Cemu, the lock):
  python3 probes/cemu/run_probe.py --batch OUT --systrace auto tests/sm4sh/nrm_hold_*.txt tests/sm4sh/nrm_kd_*.txt ...
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.realpath(__file__))))
T = os.path.join(ROOT, "tests/sm4sh")


def split(path):
    head, body = [], []
    for ln in open(path).read().splitlines():
        (body if re.match(r"^\d+ ", ln) else head).append(ln)
    return head, body


def write(name, note, head, body, extra, ticks, percent=None, dummy=True):
    head = [h for h in head if not h.startswith("#") and not (h.startswith("dummy") and not dummy)]
    if percent:
        head = head + ["percent 1 %d" % percent]
    lines = ["# %s" % note,
             "#   probes/cemu/run_probe.py --systrace auto tests/sm4sh/%s.txt out.jsonl --ticks %d" % (name, ticks)]
    lines += head + [""] + body + extra
    open(os.path.join(T, name + ".txt"), "w").write("\n".join(lines) + "\n")
    print(name, ticks)


def hold(name, grab, percent, what, mash=None):
    head, body = split(os.path.join(T, grab + ".txt"))
    z = next(i for i, ln in enumerate(body) if ln.split()[2] == "Z")
    tz = int(body[z].split()[0])
    keep = body[:z + 2]
    extra = []
    if mash:
        t0 = tz + 20
        for i in range(60):
            t = t0 + 2 * i
            if mash == "stick":
                extra.append("%d 1 - %d 0" % (t, 1 if i % 2 == 0 else -1))
            else:
                extra.append("%d 1 %s 0 0" % (t, "A" if i % 2 == 0 else "-"))
        extra.append("%d 1 - 0 0" % (t0 + 120))
    write(name, "%s: the hold's own time-out, %s (S4-22, claim sm4sh.catch.hold-time); grab at %d, the grabber's pad is idle after it" % (grab, what, tz),
          head, keep, extra, tz + 520, percent, dummy=not mash)


def knock(name, base, press, what, ticks, p1):
    head, body = split(os.path.join(T, base + ".txt"))
    extra = ["%d 1 %s %s %s" % (t, b, sx, sy) for (t, b, sx, sy) in p1]
    write(name, "%s: %s (S4-22, claim sm4sh.damage.down-inputs)" % (base, what), head, body, extra, ticks, dummy=False)


def main():
    for pc in (50, 100, 150):
        hold("nrm_hold_mario_fox_p%d" % pc, "nrm_mario_grab", pc, "Mario holds Fox at %d percent" % pc)
    for v in ("purin", "koopa"):
        for pc in (0, 100):
            hold("nrm_hold_mario_%s_p%d" % (v, pc), "nrm_mario_vs_%s_grab" % v, pc, "Mario holds %s at %d percent" % (v, pc))
    hold("nrm_hold_marth_fox_p100", "nrm_marth_grab", 100, "Marth holds Fox at 100 percent")
    hold("nrm_hold_mario_fox_mashs", "nrm_mario_grab", 0, "Fox mashes the stick (left / right every 2 ticks from 20 ticks into the hold)", "stick")
    hold("nrm_hold_mario_fox_mashb", "nrm_mario_grab", 0, "Fox mashes A (every 2 ticks from 20 ticks into the hold)", "btn")
    hold("nrm_hold_mario_fox_mashs100", "nrm_mario_grab", 100, "Fox at 100 percent mashes the stick", "stick")

    # the lying fighter: Roy's up smash (face down, DamageFall 486, floor 507, DownWait 533) and Marth's up tilt (face up, floor 444, DownWait 470)
    for tag, base, floor, wait, tm in (("d", "nrm_roy_down", 507, 533, 820), ("u", "nrm_marth_tilts", 444, 470, 760)):
        if tag == "u":
            # the up tilt alone: the script stops at its first attack (the later tilts would hit Fox again)
            h, b = split(os.path.join(T, base + ".txt"))
            b = [ln for ln in b if int(ln.split()[0]) <= 388]
            base_name = "nrm_kd_u_base"
            write(base_name, "Marth's up tilt on an idle Fox, no input (the base of the nrm_kd_u scripts; Fox lands face up at 444)", h, b, [], 600, dummy=False)
            base = base_name
        tp = lambda k: floor - k          # a press k ticks before the floor
        if tag == "d":
            for k in (10, 7, 4, 1, 0):
                knock("nrm_kd_%s_tech%d" % (tag, k), base, 0, "Fox presses shield %d ticks before the floor (%d), no stick" % (k, floor), tm, [(tp(k), "R", 0, 0), (tp(k) + 2, "-", 0, 0)])
            knock("nrm_kd_d_techl", base, 0, "Fox presses shield with the stick left, 4 ticks before the floor", tm, [(tp(4), "R", -1, 0), (tp(4) + 2, "-", 0, 0)])
            knock("nrm_kd_d_techr", base, 0, "Fox presses shield with the stick right, 4 ticks before the floor", tm, [(tp(4), "R", 1, 0), (tp(4) + 2, "-", 0, 0)])
        else:
            knock("nrm_kd_u_tech4", base, 0, "Fox presses shield 4 ticks before the floor (%d)" % floor, tm, [(tp(4), "R", 0, 0), (tp(4) + 2, "-", 0, 0)])
            knock("nrm_kd_u_techl", base, 0, "Fox presses shield with the stick left, 4 ticks before the floor", tm, [(tp(4), "R", -1, 0), (tp(4) + 2, "-", 0, 0)])
        g = wait + 8       # inside DownWait
        opts = [("up", "-", 0, 1), ("left", "-", -1, 0), ("right", "-", 1, 0), ("down", "-", 0, -1), ("a", "A", 0, 0), ("jump", "X", 0, 0), ("shield", "R", 0, 0)]
        for nm, b, sx, sy in opts:
            if tag == "u" and nm in ("down", "shield"):
                continue
            knock("nrm_kd_%s_g%s" % (tag, nm), base, 0, "Fox presses %s (%s %s %s) in DownWait, tick %d" % (nm, b, sx, sy, g), tm,
                  [(g, b, sx, sy), (g + 4, "-", 0, 0)])
        knock("nrm_kd_%s_gearly" % tag, base, 0, "Fox presses the stick right during DownBound (tick %d, the floor %d)" % (floor + 8, floor), tm,
              [(floor + 8, "-", 1, 0), (floor + 12, "-", 0, 0)])
        knock("nrm_kd_%s_glate" % tag, base, 0, "Fox presses the stick right late in DownWait (tick %d)" % (wait + 150), tm,
              [(wait + 150, "-", 1, 0), (wait + 154, "-", 0, 0)])
    # the tumble: DamageFall of Roy's up smash from 486 (the floor at 507)
    for nm, b, sx, sy in (("jump", "X", 0, 0), ("attack", "A", 0, 0), ("airdodge", "R", 0, 0), ("special", "B", 0, 0)):
        knock("nrm_kd_d_fall_%s" % nm, "nrm_roy_down", 0, "Fox presses %s in DamageFall (tick 492; the floor is at 507)" % nm, 650, [(492, b, sx, sy), (494, "-", 0, 0)])
    hold_thr = "nrm_mario_grab"
    h, b = split(os.path.join(T, hold_thr + ".txt"))
    write("nrm_thr_mario_fox_p100", "nrm_mario_grab (grab, forward throw) with Fox at 100 percent: the throw's rate by percent (S4-22)", h, b, [], 540, 100)


if __name__ == "__main__":
    sys.exit(main())
