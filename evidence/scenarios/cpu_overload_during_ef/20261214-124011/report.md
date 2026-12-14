# Scenario cpu_overload_during_ef: PASS

Run 20261214-124011. Two busy threads at FIFO 40 (one per vCPU, below the supervisor) for 15 s during the emergency stop; a 4 s tracelogger capture of the kernel scheduler during the overload.

- Requirements: 9.2
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 40 s
- Faults: t=12 s hog: `bin/hog -p 40 -t 2 -d 15`
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| car stopped, hazards on, brake hold | pass | final speed 0.00 km/h, hazards 1, brake hold 1, doors 1 |
| lane kept during the stop | pass | max abs lane offset during the stop 0.000 m (limit 0.5 m) |
| vctl deadline misses | pass | 0 deadline misses in 2108 cycles (sampled lateness max 13.42 ms) |
| recording continuous through the overload (lfrec at FIFO 41) | pass | largest gap between 20 ms samples 39 ms over 2050 samples (limit 100 ms) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.088 | vctl_back |  | 0 |
| 0.032 | calibrated |  | 0 |
| 1.032 | availability |  | 0 |
| 6.032 | microsleep |  | 1000 |
| 8.032 | sleep |  | 3000 |
| 11.032 | unresponsive |  | 6000 |
| 12.293 | availability |  | 0 |
| 14.032 | ef_requested |  | 3000 |
| 14.073 | ef_engaged |  | 41 |
| 24.232 | standstill |  | 10200 |
| 27.052 | availability |  | 0 |
| 40.212 | availability |  | 0 |
