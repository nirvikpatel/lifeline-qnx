#!/usr/bin/env python3
"""Summarise a traceprinter dump of a Lifeline run (Requirement 12.4): CPU time per process on each vCPU, and
the scheduling latency of the safety-path threads (THREADY -> THRUNNING, i.e. how long a thread that became ready
waited for a CPU), computed from the kernel's own event timestamps.

Usage: python tools/trace_summary.py <trace_print.txt> [-o summary.md]
"""
import argparse
import re
import sys
from collections import defaultdict
from pathlib import Path

EV = re.compile(r"^t:0x([0-9a-f]+) CPU:(\d+) (\S+)\s+:(\S+)\s*(.*)$")
KV = re.compile(r"(\w+):(\S+)")
SAFETY = ("vehsim", "fallback_brake", "vctl", "supervisor", "ecall")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dump", type=Path)
    ap.add_argument("-o", type=Path)
    args = ap.parse_args()
    lines = args.dump.read_text(errors="replace").splitlines()
    hz = next(int(l.split("::")[1]) for l in lines if "TRACE_CYCLES_PER_SEC" in l)
    names = {}
    pending_pid = None
    for l in lines:  # PROCCREATE_NAME events carry "pid:" and "name:" on continuation lines
        s = l.strip()
        if s.startswith("pid:"):
            pending_pid = s.split(":", 1)[1]
        elif s.startswith("name:") and pending_pid:
            names[pending_pid] = s.split(":", 1)[1].rsplit("/", 1)[-1]
            pending_pid = None

    running = {}                          # cpu -> (pid, t)
    cpu_time = defaultdict(int)           # (pid) -> cycles
    ready_at = {}                         # (pid, tid) -> t
    waits = defaultdict(list)             # pid -> [cycles]
    t_first = t_last = None
    for l in lines:
        m = EV.match(l)
        if not m:
            continue
        t, cpu, cls, ev, rest = int(m.group(1), 16), int(m.group(2)), m.group(3), m.group(4), m.group(5)
        t_first = t if t_first is None else t_first
        t_last = t
        if cls != "THREAD":
            continue
        kv = dict(KV.findall(rest))
        pid, tid = kv.get("pid"), kv.get("tid")
        if ev == "THREADY":
            ready_at[(pid, tid)] = t
        elif ev == "THRUNNING":
            if cpu in running:
                p0, t0 = running[cpu]
                cpu_time[p0] += t - t0
            running[cpu] = (pid, t)
            r = ready_at.pop((pid, tid), None)
            if r is not None and t >= r:
                waits[pid].append(t - r)
    span = (t_last - t_first) / hz if t_first is not None else 0.0
    ncpu = len({c for c, _ in running.items()}) or 1

    def name(pid):
        return names.get(pid, "kernel/idle" if pid == "1" else f"pid {pid}")

    total = sum(cpu_time.values()) or 1
    out = [f"# Kernel trace summary: {args.dump.parent.name}", "",
           f"{span:.2f} s of kernel events on {ncpu} vCPUs (`tracelogger -s`, interrupt and kernel-call classes "
           f"filtered out), decoded with `traceprinter`; summarised by tools/trace_summary.py.", "",
           "## CPU time by process", "", "| Process | CPU time | Share of all CPUs |", "|---|---|---|"]
    by_name = defaultdict(int)
    for pid, c in cpu_time.items():
        by_name[name(pid)] += c
    for n, c in sorted(by_name.items(), key=lambda x: -x[1])[:12]:
        out.append(f"| {n} | {c / hz * 1000:.1f} ms | {100 * c / total:.1f}% |")
    out += ["", "## Scheduling latency of the safety path (ready -> running)", "",
            "| Process | Wake-ups | p50 | p99 | max |", "|---|---|---|---|---|"]
    for pid, w in sorted(waits.items(), key=lambda x: name(x[0])):
        if name(pid) not in SAFETY:
            continue
        w = sorted(w)
        q = lambda p: w[min(len(w) - 1, int(p / 100 * len(w)))] / hz * 1e6  # noqa: E731
        out.append(f"| {name(pid)} | {len(w)} | {q(50):.1f} us | {q(99):.1f} us | {w[-1] / hz * 1e6:.1f} us |")
    text = "\n".join(out) + "\n"
    if args.o:
        args.o.write_text(text, encoding="utf-8")
    print(text)


if __name__ == "__main__":
    sys.exit(main())
