# Scenario cpu_overload_during_ef: PASS

Run 20261214-122515. Two busy threads at FIFO 40 (one per vCPU, below the supervisor) for 15 s during the emergency stop; a 4 s tracelogger capture of the kernel scheduler during the overload.

- Requirements: 9.2
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 40 s
- Faults: t=12 s hog: `bin/hog -p 40 -t 2 -d 15`
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| car stopped, hazards on, brake hold | pass | final speed 0.00 km/h, hazards 1, brake hold 1, doors 1 |
| lane kept during the stop | pass | max abs lane offset during the stop 0.000 m (limit 0.5 m) |
| vctl deadline misses | pass | 0 deadline misses in 2108 cycles (sampled lateness max 6.94 ms) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.073 | vctl_back |  | 0 |
| 0.027 | calibrated |  | 0 |
| 1.027 | availability |  | 0 |
| 6.027 | microsleep |  | 1000 |
| 8.027 | sleep |  | 3000 |
| 11.027 | unresponsive |  | 6000 |
| 12.288 | availability |  | 0 |
| 14.027 | ef_requested |  | 3000 |
| 14.068 | ef_engaged |  | 40 |
| 24.227 | standstill |  | 10199 |
| 27.047 | availability |  | 0 |
| 27.249 | vctl_lost |  | 0 |
| 27.267 | vctl_back |  | 0 |
| 40.227 | availability |  | 0 |
