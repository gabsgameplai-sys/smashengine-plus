#!/usr/bin/env python3
"""smfirst.py DIFF...: the first tick with a non-pose difference in each tracediff report (suite output *.diff), and the fields
differing there, one line each: for choosing a `--to-tick N-1` window of a new scenario (the named cause goes in the suite arm's comment)."""
import re
import sys


def main():
    for f in sys.argv[1:]:
        tick = None
        first = None
        fields = []
        for line in open(f):
            m = re.match(r"tick (\d+):", line)
            if m:
                tick = int(m.group(1))
                if first is not None and tick != first:
                    break
                continue
            m = re.match(r"\s+(\S+?):", line)
            if m and tick is not None and "hurtboxes" not in m.group(1):
                first = tick
                fields.append(m.group(1))
        print("%-26s %s %s" % (f.split("/")[-1][:-5], first if first is not None else "-", ",".join(fields)[:150]))


if __name__ == "__main__":
    main()
