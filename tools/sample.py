#!/usr/bin/env python3
"""Name the functions of a KHR_SAMPLE file (port/host/linux/sample.c): where the game's thread spends its time.

    python3 tools/sample.py build/linux/khrevita SAMPLES [--most N]

Prints the share of each function, most first."""
import argparse
import bisect
import subprocess


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("binary")
    ap.add_argument("samples")
    ap.add_argument("--most", type=int, default=50)
    a = ap.parse_args()
    symbols = []
    for line in subprocess.run(["nm", "-n", "--defined-only", a.binary], capture_output=True, text=True, check=True).stdout.splitlines():
        address, kind, name = line.split(None, 2)
        if kind in "tTwW":
            symbols.append((int(address, 16), name))
    starts = [s[0] for s in symbols]
    counts, total = {}, 0
    for line in open(a.samples):
        n, address, *library = line.split()
        n, address = int(n), int(address, 16)
        i = bisect.bisect_right(starts, address) - 1
        name = symbols[i][1] if i >= 0 and address - starts[i] < 0x40000 else "(elsewhere)"
        name = library[0] if library else name
        counts[name] = counts.get(name, 0) + n
        total += n
    print("%d samples" % total)
    for name, n in sorted(counts.items(), key=lambda kv: -kv[1])[:a.most]:
        print("%6.2f %%  %s" % (100.0 * n / total, name))


if __name__ == "__main__":
    main()
