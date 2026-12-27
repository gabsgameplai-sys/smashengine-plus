#!/usr/bin/env python3
"""test_ult_host_clock.py ULTIMATESIM: the Ultimate effect adapter runs on the World's clock, whatever tick its host hands it (PB-U-BUG-LOOK,
2026-11-29). The app hands ult_vfx_derive its session's step counter, about 30 ticks ahead of the World's; the derived effect commands were
stamped with it while the sim's own events (req_common, the hits) carry the World's tick, so a held smash's charge flash walked 30 frames of its
loop at once, landed after the hold's remove_common and left Pikachu's body tinted after his down smash. `ultimatesim --host-tick-offset 30`
hands the adapter the step's tick + 30, as the app does: the effect log must equal the plain run's.

Needs the user's extracted game data (ULTX, the arc cache) and the traces (SM_TRACES, default <repo>/build-sim/ultimate); exits 77 (skipped)
without them."""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# a common effect kind with its FLASH (Lucario's charge_max), a smash with script effects and a FLASH_FRM (Pikachu)
# PB-W-UFX-TINT: element hits (the house's hit events, stamped with the host's tick, start the fire / electric kinds and their colours: the whole
# effects clock is offset now, so they are checked too): Pikachu's jolt on Fox, Pyra's fire
SCENARIOS = ["sp_lucario_ground", "sp_pikachu_nrm_usmash_dsmash", "sp_pikachu_ground", "sp_eflame_hit"]
OFFSET = 30


def main():
    if len(sys.argv) < 2:
        print("usage: test_ult_host_clock.py ULTIMATESIM", file=sys.stderr)
        return 2
    sim = sys.argv[1]
    traces = os.environ.get("SM_TRACES", os.path.join(ROOT, "build-sim"))
    if os.path.basename(traces.rstrip("/")) != "ultimate":
        traces = os.path.join(traces, "ultimate")
    if not os.environ.get("ULTX") or not os.path.isdir(traces):
        print("SKIP: needs ULTX and the Ultimate traces (SM_TRACES)")
        return 77
    fails, ran = 0, 0
    with tempfile.TemporaryDirectory() as tmp:
        for scen in SCENARIOS:
            trace = os.path.join(traces, scen + ".jsonl")
            inputs = os.path.join(ROOT, "tests", "ultimate", scen + ".txt")
            if not os.path.exists(trace) or not os.path.exists(inputs):
                print(f"SKIP {scen}: no trace or inputs")
                continue
            logs = []
            for off in (0, OFFSET):
                fx = os.path.join(tmp, f"{scen}.{off}.fx")
                r = subprocess.run([sim, "--inputs", inputs, "--trace", trace, "--fx-out", fx, "--host-tick-offset", str(off), "--out", os.devnull],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
                if not os.path.exists(fx):
                    print(f"FAIL {scen}: ultimatesim exited {r.returncode}: {r.stderr[-300:]}")
                    fails += 1
                    break
                logs.append(open(fx).read().splitlines())
            if len(logs) < 2:
                continue
            ran += 1
            a, b = logs
            diff = [i for i in range(max(len(a), len(b))) if (a[i] if i < len(a) else None) != (b[i] if i < len(b) else None)]
            if diff:
                i = diff[0]
                print(f"FAIL {scen}: {len(diff)} of {len(a)} effect log rows change with the host's tick {OFFSET} ahead; first:\n  {a[i] if i < len(a) else '-'}\n  {b[i] if i < len(b) else '-'}")
                fails += 1
            else:
                print(f"ok {scen}: {len(a)} effect log rows, the same with the host's tick {OFFSET} ahead")
    if not ran and not fails:
        print("SKIP: no scenario ran")
        return 77
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
