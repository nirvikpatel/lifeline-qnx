# G1: 20 ms timer lateness on the QNX VM

Measured 2026-12-02 with `tools/probes/timer_probe.c` (`bin/timer_probe -r -d 600 -o <csv>`): SCHED_FIFO 50,
CLOCK_MONOTONIC one-shot absolute timer re-armed for each release, pulse delivery, 30000 releases per run.

Environment: Dell Latitude 3480, Intel Core i5-7200U (2 cores / 4 threads), Windows 11 Home, power plan
High performance, on AC, Windows virtualization-based security off. VMware Workstation Pro, VM with 2 vCPU,
4 GB, `priority.grabbed = "high"` and `priority.ungrabbed = "high"` in the .vmx. QNX OS 8.0.0 x86_64.

| Run | Host load | p50 | p99 | p99.9 | max | misses |
|---|---|---|---|---|---|---|
| `g1_idle` | none | 0.39 ms | 0.85 ms | 1.23 ms | 2.26 ms | 0 of 30000 |
| `g1_loaded` | `tools/host_load.py` (4 busy processes) | 0.40 ms | 0.87 ms | 1.47 ms | 4.07 ms | 0 of 30000 |

Pass condition (design.md, G1): p99 under 2 ms idle and under 5 ms loaded. Both pass.

Before the VMware priority change, the same probe showed wake-up gaps of up to 511 ms and 3382 of 30000
releases with no wake-up under host load (and up to 480 ms gaps idle). Those runs are not kept here; the
numbers are recorded in docs/SETUP.md.

CSV columns: `release` (index; a gap means a skipped release), `wake_mono_ns`, `lateness_ns`.
