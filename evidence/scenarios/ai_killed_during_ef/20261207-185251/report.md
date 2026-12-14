# Scenario ai_killed_during_ef: PASS

Run 20261207-185251. The AI dies 2 s into the emergency stop (scripted AI stops sending).

- Requirements: 5.4, 9.3
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 40 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| monitoring unavailable within 270 ms | pass | availability 2 211.0 ms after ai:16 (limit 290 ms, 20 ms sampling) |
| EF engaged before the AI died | pass | ef_engaged 9.061 s after ai:5 (window -..11 s) |
| car stopped, hazards on, brake hold | pass | final speed 0.00 km/h, hazards 1, brake hold 1, doors 1 |
| lane kept during the stop | pass | max abs lane offset during the stop 0.000 m (limit 0.5 m) |
| vctl deadline misses | pass | 0 deadline misses in 2108 cycles (sampled lateness max 1.85 ms) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.089 | vctl_back |  | 0 |
| 0.011 | calibrated |  | 0 |
| 1.011 | availability |  | 0 |
| 6.031 | microsleep |  | 1000 |
| 8.031 | sleep |  | 3000 |
| 11.031 | unresponsive |  | 6000 |
| 14.031 | ef_requested |  | 3000 |
| 14.071 | ef_engaged |  | 39 |
| 16.211 | availability |  | 0 |
| 24.231 | standstill |  | 10200 |
