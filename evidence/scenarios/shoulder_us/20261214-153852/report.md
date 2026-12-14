# Scenario shoulder_us: PASS

Run 20261214-153852. US road profile (ef_region = us: FHWA Interstate, 12 ft lanes, 10 ft right shoulder) at 105 km/h (65 mph): driver falls asleep, the Emergency Function moves onto the right shoulder and stops there.

- Requirements: 7.2, 7.3, 7.4, 7.5
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 105 -g 90 -L 105`, driver inputs: `-a`, duration 42 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| EF requested <= 5.0 s after the distinct warning phase started | pass | ef_requested 3.020 s after event:unresponsive (window 2.9..5 s) |
| stopped on the hard shoulder (US profile, right) | pass | stopped on the hard shoulder (US): final offset -3.35 m (target -3.35 m ± 0.3), max beyond target 0.04 m |
| deceleration <= 3.0 m/s^2 | pass | max deceleration during the stop 3.00 m/s^2 (limit 3) |
| car stopped, hazards on, brake hold | pass | final speed 0.00 km/h, hazards 1, brake hold 1, doors 1 |
| emergency record acknowledged within 1 s of standstill | pass | record acknowledged 5 ms after the standstill notification (limit 1000 ms) |
| vctl deadline misses | pass | 0 deadline misses in 2208 cycles (sampled lateness max 1.93 ms) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.083 | vctl_back |  | 0 |
| 0.017 | calibrated |  | 0 |
| 1.017 | availability |  | 0 |
| 6.017 | microsleep |  | 1000 |
| 8.017 | sleep |  | 3000 |
| 11.017 | unresponsive |  | 6000 |
| 14.037 | ef_requested |  | 3019 |
| 14.077 | ef_engaged |  | 39 |
| 29.657 | standstill |  | 15619 |
| 42.197 | availability |  | 0 |
