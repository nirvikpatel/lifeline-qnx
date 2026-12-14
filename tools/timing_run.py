#!/usr/bin/env python3
"""vctl timing evidence (Requirement 12.3, Task 12.5): run the whole system under SLM for N minutes and report
the release lateness of every vctl cycle (p50, p99, max, deadline misses) from vctl's own histogram.

Modes:
  idle     system running, attentive scripted AI, Assisted Mode at 90 km/h
  qnxload  the same plus bin/hog: one busy thread per vCPU at FIFO 40 (below the supervisor) for the whole run
  aihog    the real dsm_ai burning 80 ms of CPU per frame (inside its sporadic budget) while camsend streams
           (needs host/camsend.py running on Windows; the script tells you)
Writes evidence/timing/<mode>.md and <mode>_hist.csv.

Usage: python tools/timing_run.py [--minutes 10] idle|qnxload
"""
import argparse
import datetime
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lf_target  # noqa: E402

OUT = lf_target.REPO / "evidence" / "timing"
BIN_US = 100


def parse(line):
    p = line.split()
    assert p[0] == "HIST", line
    return {"cycles": int(p[1]), "misses": int(p[2]), "max_ns": int(p[3]), "total": int(p[4]),
            "hist": [int(x) for x in p[5:]]}


def pct(hist, q):
    total = sum(hist)
    acc = 0
    for i, n in enumerate(hist):
        acc += n
        if acc * 100 >= total * q:
            return (i + 0.5) * BIN_US / 1000  # bin centre, ms
    return float("nan")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mode", choices=("idle", "qnxload"))
    ap.add_argument("--minutes", type=float, default=10)
    args = ap.parse_args()
    cfg = lf_target.load_target()
    secs = args.minutes * 60
    hog = f"bin/hog -p 40 -t 2 -d {secs + 5:.0f} > /tmp/lf_hog.log 2>&1 &" if args.mode == "qnxload" else ""
    script = f"""cd /data/lifeline || exit 1
sh system/stop.sh >/dev/null 2>&1
echo '0 0 0.9 0.9 0.9 0.9' > /tmp/lf_ai_ok.txt
LF_NO_AI=1 sh system/start.sh -v 90 -g 80 -L 90 > /tmp/lf_timing_start.log 2>&1
on -p 10f bin/lfinput -a -d {secs + 20:.0f} > /dev/null 2>&1 &
on -p 18f bin/fake_ai -s /tmp/lf_ai_ok.txt -d {secs + 20:.0f} > /dev/null 2>&1 &
sleep 5
{hog}
bin/lfhist
sleep {secs:.0f}
bin/lfhist
pidin -F '%N %p %J' | grep -E 'vctl|vehsim|fallback|supervisor|hog' | sort -u
sh system/stop.sh >/dev/null 2>&1
"""
    started = datetime.datetime.now().isoformat(timespec="seconds")
    print(f"timing run '{args.mode}', {args.minutes:g} min (started {started}) ...", flush=True)
    stdout = lf_target.run_detached(cfg, script, secs + 10, "lf_timing")
    lines = [l for l in stdout.splitlines() if l.startswith("HIST")]
    if len(lines) != 2:
        print(stdout)
        sys.exit("did not get two histogram readings")
    a, b = parse(lines[0]), parse(lines[1])
    hist = [y - x for x, y in zip(a["hist"], b["hist"])]
    cycles = b["cycles"] - a["cycles"]
    misses = b["misses"] - a["misses"]
    n = sum(hist)
    last_bin = max((i for i, v in enumerate(hist) if v), default=0)
    procs = [l for l in stdout.splitlines() if l and not l.startswith("HIST")]
    OUT.mkdir(parents=True, exist_ok=True)
    with open(OUT / f"{args.mode}_hist.csv", "w", encoding="utf-8", newline="\n") as f:
        f.write("bin_start_ms,bin_end_ms,cycles\n")
        for i, v in enumerate(hist):
            f.write(f"{i * BIN_US / 1000:.1f},{(i + 1) * BIN_US / 1000:.1f},{v}\n")
    desc = {"idle": "system running (Assisted Mode at 90 km/h, scripted attentive AI), no extra load",
            "qnxload": "as idle, plus bin/hog: 2 busy threads (one per vCPU) at SCHED_FIFO 40, below the supervisor "
                       "(45) and vctl (50), for the whole run"}[args.mode]
    md = [f"# vctl release lateness: {args.mode}", "",
          f"Run started {started}, {args.minutes:g} minutes. {desc}.", "",
          "Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell "
          "Latitude 3480 (i5-7200U); power plan High performance; VMware priority high. vctl at SCHED_FIFO 50, "
          "20 ms period, re-armed absolute CLOCK_MONOTONIC timer; lateness = wake-up time minus scheduled release "
          "(measured by vctl itself, every cycle, 0.1 ms histogram bins).", "",
          "| Cycles | p50 | p99 | p99.9 | max (bin) | deadline misses (>= 20 ms) |",
          "|---|---|---|---|---|---|",
          f"| {n} | {pct(hist, 50):.2f} ms | {pct(hist, 99):.2f} ms | {pct(hist, 99.9):.2f} ms | "
          f"{(last_bin + 1) * BIN_US / 1000:.1f} ms | {misses} |", "",
          f"vctl's own counters over the run: {cycles} cycles, {misses} misses. Histogram: `{args.mode}_hist.csv`.",
          "", "Processes at the end of the run (name, priority, state):", "", "```", *procs, "```", ""]
    (OUT / f"{args.mode}.md").write_text("\n".join(md), encoding="utf-8")
    print("\n".join(md[6:9]))
    print(f"wrote evidence/timing/{args.mode}.md")


if __name__ == "__main__":
    main()
