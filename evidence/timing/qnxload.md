# vctl release lateness: qnxload

Run started 2026-12-03T02:01:50, 10 minutes. as idle, plus bin/hog: 2 busy threads (one per vCPU) at SCHED_FIFO 40, below the supervisor (45) and vctl (50), for the whole run.

Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high. vctl at SCHED_FIFO 50, 20 ms period, re-armed absolute CLOCK_MONOTONIC timer; lateness = wake-up time minus scheduled release (measured by vctl itself, every cycle, 0.1 ms histogram bins).

| Cycles | p50 | p99 | p99.9 | max (bin) | deadline misses (>= 20 ms) |
|---|---|---|---|---|---|
| 30000 | 1.45 ms | 2.65 ms | 2.65 ms | 3.2 ms | 0 |

vctl's own counters over the run: 30000 cycles, 0 misses. Histogram: `qnxload_hist.csv`.

Processes at the end of the run (name, priority, state):

```
fallback_brake      55f RECEIVE       
hog                 40f READY         
hog                 40f RUNNING       
hog                 61f JOIN          
supervisor          10f RECEIVE       
supervisor          45f RECEIVE       
vctl                50f RECEIVE       
vehsim              24f REPLY         
vehsim              50f RECEIVE       
vehsim              60f RECEIVE       
```
