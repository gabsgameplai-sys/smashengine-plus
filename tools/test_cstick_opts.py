#!/usr/bin/env python3
"""test_cstick_opts.py MELEESIM BRAWLSIM SM4SHSIM ULTIMATESIM: the C-stick smash hold and the C-stick modes of Melee, Brawl,
Smash 4 and Ultimate (research/ui/controls_plan.md §3, §4.2 .. §4.5).

Each game runs a scenario that holds the C-stick out (forward, and up / down where the scenario has them) with the sims'
--input-opts, and checks the recorded fighter's statuses:
- the smash hold: on, a C-stick smash charges while the stick stays out; off, it goes off at once. Each game's default is its
  own (Melee and Brawl no hold, Smash 4 and Ultimate hold; claims brawl.input.cstick-smash-hold, sm4sh.input.cstick-smash-hold,
  ult.input.cstick-hold), and the default run is byte-identical to the same options spelled out;
- the modes (Brawl, Smash 4, Ultimate): tilt / attack gives the tilt the C-stick points to, special the special that way, jump a
  jump, shield the guard, grab the grab; off nothing.
Melee has the hold only (its C-stick is the smash stick; a tilt mode is an open decision, controls_plan.md §9).

Needs the user's game data (MELEE_ISO, BRAWL_ISO, ULTX and the Smash 4 image as the suites find them) and the traces (SM_TRACES,
default <repo>/build-sim): a game whose data or traces are missing is skipped; exits 77 when every game is."""
import json
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
fails = 0


def check(cond, what):
    global fails
    print(("ok   " if cond else "FAIL ") + what)
    if not cond:
        fails += 1


def states(path, port):
    """tick -> state name of the fighter on `port`."""
    out = {}
    for line in open(path):
        if not line.startswith("{"):
            continue
        d = json.loads(line)
        if len(d.get("fighters", [])) <= port:   # (before the fighters are in)
            continue
        f = d["fighters"][port]
        out[d["tick"]] = f.get("state_name") or str(f.get("state"))
    return out


def within(st, a, b):
    return {st[t] for t in range(a, b + 1) if t in st}


class Game:
    def __init__(self, tmp, name, cmd, script, trace, port, ticks):
        self.tmp, self.name, self.cmd, self.script, self.trace, self.port, self.ticks = tmp, name, cmd, script, trace, port, ticks
        self.n = 0

    def run(self, opts):
        """(statuses, the output's bytes) with `opts` for the recorded fighter's player, None when the sim fails."""
        self.n += 1
        out = os.path.join(self.tmp, f"{self.name}_{self.n}.jsonl")
        cmd = self.cmd + ["--inputs", self.script, "--trace", self.trace, "--out", out, "--ticks", str(self.ticks)]
        if opts:
            cmd += ["--input-opts", f"P{self.port + 1}:{opts}"]
        r = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
        if r.returncode != 0 or not os.path.exists(out):
            check(False, f"{self.name} {opts or 'defaults'}: the sim exited {r.returncode}: {r.stderr[-300:]}")
            return None, b""
        data = open(out, "rb").read()
        st = states(out, self.port)
        os.remove(out)
        return st, data

    def same_as_default(self, explicit):
        _, a = self.run("")
        _, b = self.run(explicit)
        check(a and a == b, f"{self.name}: the defaults are the run with {explicit} (byte-identical)")

    def modes(self, ticks, expect):
        """`expect`: mode -> the status the C-stick's press at each tick of `ticks` starts (a list), or None for 'nothing'."""
        for mode, names in expect.items():
            st, _ = self.run("cstick=" + mode)
            if st is None:
                continue
            if names is None:
                got = set().union(*(within(st, t, t + 10) for t in ticks))
                check(got <= {"Wait", "WAIT"}, f"{self.name} cstick={mode}: the C-stick does nothing ({sorted(got)})")
                continue
            for t, want in zip(ticks, names):
                got = within(st, t, t + 2)
                check(want in got, f"{self.name} cstick={mode}: {want} at {t} (got {sorted(got)})")


def melee(tmp, sim, traces):
    iso = os.environ.get("MELEE_ISO", os.path.expandvars("$SM_GAMEDATA_DIR/melee_usa.iso"))
    trace = os.path.join(traces, "melee", "specials", "specials_smash_charge.exp.jsonl")
    if not os.path.exists(iso) or not os.path.exists(trace):
        print("skip melee: no MELEE_ISO or trace")
        return False
    g = Game(tmp, "melee", [sim, "--iso", iso], os.path.join(ROOT, "tests", "melee", "controls", "ctl_cstick_hold_opt.txt"), trace, 0, 300)
    # the C-stick forward 200 .. 230: the forward smash's anim frame stays at its charge frame while held
    st, _ = g.run("")
    if st:
        check(within(st, 241, 250) == {"Wait"}, "melee default (no hold): the smash is over by 241, as with no hold")
    st, _ = g.run("cstick_hold=on")
    if st:
        check(within(st, 200, 260) == {"AttackS4S"}, "melee cstick_hold=on: the smash lasts past 260 (charged to the stick's return at 230)")
    g.same_as_default("cstick_hold=off")
    st, _ = g.run("cstick=tilt")   # (no mode in Melee: read as its smash stick)
    if st:
        check("AttackS4S" in within(st, 200, 202), "melee cstick=tilt: no mode in Melee, still the smash")
    return True


def brawl(tmp, sim, traces):
    iso = os.environ.get("BRAWL_ISO", os.path.expandvars("$SM_CACHE_DIR/brawl_extract"))
    trace = os.path.join(traces, "brawl", "controls", "ctl_cstick_hold.jsonl")
    if not os.path.exists(iso) or not os.path.exists(trace):
        print("skip brawl: no BRAWL_ISO or trace")
        return False
    g = Game(tmp, "brawl", [sim, "--iso", iso], os.path.join(ROOT, "tests", "brawl", "controls", "ctl_cstick_hold.txt"), trace, 1, 860)
    st, _ = g.run("")
    if st:
        check("Attack_S4_Hold" not in within(st, 300, 699), "brawl default (no hold): the C-stick smashes never charge (claim brawl.input.cstick-smash-hold)")
        check("Attack_S4_Hold" in within(st, 700, 760), "brawl default: the stick smash with A held charges")
    st, _ = g.run("cstick_hold=on")
    if st:
        check(within(st, 305, 359) == {"Attack_S4_Hold"} and "Attack_S4" in within(st, 360, 361),
              "brawl cstick_hold=on: the forward smash holds 305 .. 359 and goes off when the stick goes back")
    g.same_as_default("cstick=smash,cstick_hold=off")
    # (Brawl's status names: 39 / 40 / 41 Attack_S3 / Hi3 / Lw3; Mario's specials 275 side, 276 up, 277 down)
    g.modes([300, 400, 500], {"attack": ["39", "40", "41"], "tilt": ["39", "40", "41"], "special": ["275", "276", "277"],
                              "jump": ["Jump_Squat"] * 3, "shield": ["Guard_On"] * 3, "grab": ["Catch"] * 3, "off": None})
    return True


def sm4sh(tmp, sim, traces):
    trace = os.path.join(traces, "sm4sh", "controls", "ctl_cstick_hold.jsonl")
    if not os.path.exists(trace):
        print("skip sm4sh: no trace")
        return False
    g = Game(tmp, "sm4sh", [sim], os.path.join(ROOT, "tests", "sm4sh", "controls", "ctl_cstick_hold.txt"), trace, 0, 920)
    st, _ = g.run("")
    if st is None:
        return True
    # the game's own, hold (claim sm4sh.input.cstick-smash-hold: the GamePad's C-stick held forward 60 ticks holds the charge until it goes back)
    check(within(st, 305, 359) == {"AttackS4Hold"} and "AttackS4" in within(st, 360, 361),
          "sm4sh default (hold): the forward smash holds while the C-stick is out and goes off when it goes back")
    check("AttackHi4Hold" in within(st, 420, 480) and "AttackLw4Hold" in within(st, 540, 600), "sm4sh default: the up and down smashes hold")
    check("AttackS4Hold" not in within(st, 660, 700), "sm4sh default: a 2-tick tap is an uncharged smash")
    st, _ = g.run("cstick_hold=off")
    if st:
        check(not any(s.endswith("4Hold") for s in within(st, 300, 700)), "sm4sh cstick_hold=off: no C-stick smash charges")
        check("AttackS4Hold" in within(st, 780, 840), "sm4sh cstick_hold=off: the stick smash with A held still charges")
    g.same_as_default("cstick=smash,cstick_hold=on")
    g.modes([300, 420, 540], {"tilt": ["AttackS3", "AttackHi3", "AttackLw3"], "attack": ["AttackS3", "AttackHi3", "AttackLw3"],
                              "special": ["SpecialS", "SpecialHi", "SpecialLw"], "jump": ["JumpSquat"] * 3,
                              "shield": ["GuardOn"] * 3, "grab": ["Catch"] * 3, "off": None})
    return True


def ultimate(tmp, sim, traces):
    trace = os.path.join(traces, "ultimate", "mv_cstick_hold_mario.jsonl")
    if not os.environ.get("ULTX") or not os.path.exists(trace):
        print("skip ultimate: no ULTX or trace")
        return False
    g = Game(tmp, "ultimate", [sim], os.path.join(ROOT, "tests", "ultimate", "mv_cstick_hold_mario.txt"), trace, 0, 760)
    # (Ultimate's status ids: 45 / 46 / 47 ATTACK_S4_START / HOLD / S4, 42 / 43 ATTACK_S3 / HI3, 27 GUARD_ON, 55 CATCH; Mario's
    # 477 side special, 478 up special)
    st, _ = g.run("")
    if st is None:
        return True
    check(within(st, 346, 380) == {"46"} and within(st, 466, 600) == {"46"}, "ultimate default (hold): the forward smash holds while the C-stick is out (claim ult.input.cstick-hold)")
    st, _ = g.run("cstick_hold=off")
    if st:
        check("46" not in within(st, 340, 700) and "47" in within(st, 346, 347), "ultimate cstick_hold=off: the smash goes off at once")
    g.same_as_default("cstick=smash,cstick_hold=on")
    g.modes([341, 701], {"tilt": ["42", "43"], "attack": ["42", "43"], "special": ["477", "478"], "jump": ["JUMP_SQUAT"] * 2,
                         "shield": ["27"] * 2, "grab": ["55"] * 2, "off": None})
    return True


def main():
    if len(sys.argv) < 5:
        print("usage: test_cstick_opts.py MELEESIM BRAWLSIM SM4SHSIM ULTIMATESIM", file=sys.stderr)
        return 2
    traces = os.environ.get("SM_TRACES", os.path.join(ROOT, "build-sim"))
    if os.path.basename(traces.rstrip("/")) in ("melee", "brawl", "sm4sh", "ultimate"):
        traces = os.path.dirname(traces.rstrip("/"))
    ran = 0
    with tempfile.TemporaryDirectory() as tmp:
        for fn, sim in zip((melee, brawl, sm4sh, ultimate), sys.argv[1:5]):
            ran += 1 if fn(tmp, sim, traces) else 0
    if not ran:
        print("SKIP: no game's data or traces")
        return 77
    print(f"{fails} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
