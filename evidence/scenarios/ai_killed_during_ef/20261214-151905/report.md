# Scenario ai_killed_during_ef: PASS

Run 20261214-151905. The AI dies 2 s into the emergency stop (scripted AI stops sending). The Emergency Function moves onto the hard shoulder before stopping (ef_shoulder = 1, ef_region = eu).

- Requirements: 5.4, 9.3
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 40 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| monitoring unavailable within 270 ms | pass | availability 2 194.0 ms after ai:16 (limit 290 ms, 20 ms sampling) |
| EF engaged before the AI died | pass | ef_engaged 9.052 s after ai:5 (window -..11 s) |
| car stopped, hazards on, brake hold | pass | final speed 0.00 km/h, hazards 1, brake hold 1, doors 1 |
| stopped on the hard shoulder (EU profile, right) | pass | stopped on the hard shoulder (EU): final offset -3.00 m (target -3.00 m ± 0.3), max beyond target 0.04 m |
| vctl deadline misses | pass | 0 deadline misses in 2109 cycles (sampled lateness max 1.98 ms) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.100 | vctl_back |  | 0 |
| 0.020 | calibrated |  | 0 |
| 1.020 | availability |  | 0 |
| 6.020 | microsleep |  | 1000 |
| 8.020 | sleep |  | 3000 |
| 11.020 | unresponsive |  | 6000 |
| 14.020 | ef_requested |  | 3000 |
| 14.060 | ef_engaged |  | 39 |
| 16.200 | availability |  | 0 |
| 28.240 | standstill |  | 14219 |
