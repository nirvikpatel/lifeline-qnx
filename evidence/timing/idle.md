# vctl release lateness: idle

Run started 2026-12-03T01:36:26, 10 minutes. system running (Assisted Mode at 90 km/h, scripted attentive AI), no extra load.

Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high. vctl at SCHED_FIFO 50, 20 ms period, re-armed absolute CLOCK_MONOTONIC timer; lateness = wake-up time minus scheduled release (measured by vctl itself, every cycle, 0.1 ms histogram bins).

| Cycles | p50 | p99 | p99.9 | max (bin) | deadline misses (>= 20 ms) |
|---|---|---|---|---|---|
| 30001 | 0.55 ms | 0.95 ms | 1.05 ms | 2.2 ms | 0 |

vctl's own counters over the run: 30001 cycles, 0 misses. Histogram: `idle_hist.csv`.

Processes at the end of the run (name, priority, state):

```
fallback_brake      55f RECEIVE       
supervisor          10f RECEIVE       
supervisor          45f RECEIVE       
vctl                45f RECEIVE       
vehsim              24f REPLY         
vehsim              50f RECEIVE       
vehsim              60f RECEIVE       
```
