# Scenario shoulder_too_slow_in_lane: PASS

Run 20261214-153753. Driver falls asleep at 45 km/h, below ef_shoulder_min_kmh (50): too slow to finish a lane change, so the Emergency Function stops in lane.

- Requirements: 7.2, 7.3, 7.5
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 45 -g 60 -L 45`, driver inputs: `-a`, duration 30 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| EF requested <= 5.0 s after the distinct warning phase started | pass | ef_requested 3.000 s after event:unresponsive (window 2.9..5 s) |
| stopped in lane (below 50 km/h) | pass | stopped in lane: final offset 0.00 m (target 0.00 m ± 0.3), max offset 0.00 m |
| car stopped, hazards on, brake hold | pass | final speed 0.00 km/h, hazards 1, brake hold 1, doors 1 |
| vctl deadline misses | pass | 0 deadline misses in 1609 cycles (sampled lateness max 2.27 ms) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.095 | vctl_back |  | 0 |
| 0.025 | calibrated |  | 0 |
| 1.025 | availability |  | 0 |
| 6.025 | microsleep |  | 1000 |
| 8.025 | sleep |  | 3000 |
| 11.025 | unresponsive |  | 6000 |
| 14.025 | ef_requested |  | 3000 |
| 14.065 | ef_engaged |  | 39 |
| 20.065 | standstill |  | 6040 |
| 30.205 | availability |  | 0 |
