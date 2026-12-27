#!/usr/bin/env python3
"""WAV renders of Smash 4 weapons' sounds, headless (PB-S4-WPNFX): for each weapon the scenario of a census run (tools/sm4/s4wpncensus.py
--sweep) in which it plays the most sounds, rendered offline through the game's sound and the shared mixer (sm4shsim_fx --wav-out
--wav-weapons: no music, the weapons' sounds and the fighters' plays of the same sound). Nothing is played aloud.

  tools/sm4/s4wpnwav.py CENSUS_DIR OUT_DIR [weapon ...]     (default: every weapon with a sound play)
"""
import collections, glob, json, os, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def main():
    cen, out = sys.argv[1], sys.argv[2]
    want = set(sys.argv[3:])
    os.makedirs(out, exist_ok=True)
    best = {}
    for f in glob.glob(cen + "/*.sfx"):
        n = os.path.basename(f)[:-4]
        c = collections.Counter()
        for l in open(f):
            e = json.loads(l)
            if e.get("weapon") and e["type"] == "play":
                c[e["weapon"]] += 1
        for w, k in c.items():
            if k > best.get(w, (0, ""))[0]:
                best[w] = (k, n)
    traces = os.environ["SM_TRACES"]
    for w, (k, n) in sorted(best.items()):
        if want and w not in want:
            continue
        inp = f"{cen}/{n}.txt" if n.startswith("sw_") else f"{ROOT}/tests/sm4sh/{n}.txt"
        tr = f"{traces}/sm4sh/hits/hits_jab.jsonl" if n.startswith("sw_") else f"{traces}/sm4sh/{n}.jsonl"
        wav = f"{out}/{w.replace('/', '_')}.wav"
        cmd = [f"{ROOT}/build/sm4shsim_fx", "--inputs", inp, "--trace", tr, "--out", "/dev/null", "--wav-out", wav, "--wav-weapons", "--fx-out", "/dev/null"]
        if n.startswith("sw_"):
            cmd += ["--ticks", "720"]
        subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=300)
        print(f"{w:30} {k:3} plays  {n:28} -> {wav}")


if __name__ == "__main__":
    main()
