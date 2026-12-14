# Scenario cpu_overload_during_ef: PASS

Run 20261214-154516. Two busy threads at FIFO 40 (one per vCPU, below the supervisor) for 15 s during the emergency stop; a 4 s tracelogger capture of the kernel scheduler during the overload. The Emergency Function moves onto the hard shoulder before stopping (ef_shoulder = 1, ef_region = eu).

- Requirements: 9.2
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 40 s
- Faults: t=12 s hog: `bin/hog -p 40 -t 2 -d 15`
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| car stopped, hazards on, brake hold | pass | final speed 0.00 km/h, hazards 1, brake hold 1, doors 1 |
| stopped on the hard shoulder (EU profile, right) | pass | stopped on the hard shoulder (EU): final offset -3.00 m (target -3.00 m ± 0.3), max beyond target 0.04 m |
| vctl deadline misses | pass | 0 deadline misses in 2108 cycles (sampled lateness max 2.24 ms) |
| recording continuous through the overload (lfrec at FIFO 41) | pass | largest gap between 20 ms samples 22 ms over 2050 samples (limit 100 ms) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.077 | vctl_back |  | 0 |
| 0.023 | calibrated |  | 0 |
| 1.023 | availability |  | 0 |
| 6.023 | microsleep |  | 1000 |
| 8.023 | sleep |  | 3000 |
| 11.023 | unresponsive |  | 6000 |
| 12.284 | availability |  | 0 |
| 14.023 | ef_requested |  | 3000 |
| 14.064 | ef_engaged |  | 40 |
| 27.043 | availability |  | 0 |
| 28.243 | standstill |  | 14219 |
| 40.203 | availability |  | 0 |
