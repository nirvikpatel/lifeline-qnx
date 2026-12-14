# Scenario attentive_baseline: PASS

Run 20261207-185400. Attentive driver for 40 s in Assisted Mode at 90 km/h behind a lead car: no warnings.

- Requirements: 4.2, 7.1, 7.7
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 40 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| no warnings or EF | pass | none of long_distraction, short_distractions, microsleep, sleep, unresponsive, ef_requested |
| still monitoring | pass | final state MONITORING (expected MONITORING) |
| vctl deadline misses | pass | 0 deadline misses in 2108 cycles (sampled lateness max 12.99 ms) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.079 | vctl_back |  | 0 |
| 0.021 | calibrated |  | 0 |
| 1.021 | availability |  | 0 |
| 40.201 | availability |  | 0 |
