#!/usr/bin/env python3
"""Load the Windows host CPU for timing tests (G1 "loaded" runs).

Starts one busy-loop process per logical CPU (or --procs) for --seconds, then exits.
Example: python tools/host_load.py --seconds 620
"""
import argparse
import multiprocessing as mp
import os
import time


def burn(deadline):
    x = 0
    while time.monotonic() < deadline:
        for _ in range(100000):
            x = (x * 1103515245 + 12345) & 0x7FFFFFFF


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--seconds", type=float, default=600)
    ap.add_argument("--procs", type=int, default=os.cpu_count() or 4)
    args = ap.parse_args()
    deadline = time.monotonic() + args.seconds
    procs = [mp.Process(target=burn, args=(deadline,)) for _ in range(args.procs)]
    for p in procs:
        p.start()
    print(f"host_load: {args.procs} busy processes for {args.seconds:.0f} s", flush=True)
    for p in procs:
        p.join()


if __name__ == "__main__":
    main()
