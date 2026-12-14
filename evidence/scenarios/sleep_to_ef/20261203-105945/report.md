# Scenario sleep_to_ef: PASS

Run 20261203-105945. Driver falls asleep (eyes closed from 5 s): microsleep, sleep, unresponsive, distinct warning phase, Emergency Function, standstill, emergency record.

- Requirements: 4.6, 4.7, 4.8, 7.2, 7.3, 7.4, 7.5, 10.1
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 40 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| microsleep at 1.0 s | pass | microsleep 1.006 s after ai:5 (window 1..1.1 s) |
| sleep at 3.0 s | pass | sleep 3.006 s after ai:5 (window 3..3.1 s) |
| unresponsive at 6.0 s of eye closure | pass | unresponsive 6.006 s after ai:5 (window 6..6.1 s) |
| EF requested <= 5.0 s after the distinct warning phase started | pass | ef_requested 3.000 s after event:unresponsive (window 2.9..5 s) |
| EF engaged within one 20 ms period (+ one tick) | pass | ef_engaged 0.040 s after event:ef_requested (window -..0.06 s) |
| deceleration <= 3.0 m/s^2 | pass | max deceleration during the stop 3.00 m/s^2 (limit 3) |
| emergency record acknowledged within 1 s of standstill | pass | record acknowledged 21 ms after the standstill notification (limit 1000 ms) |
| car stopped, hazards on, brake hold | pass | final speed 0.00 km/h, hazards 1, brake hold 1, doors 1 |
| lane kept during the stop | pass | max abs lane offset during the stop 0.000 m (limit 0.5 m) |
| vctl deadline misses | pass | 0 deadline misses in 2108 cycles (sampled lateness max 2.17 ms) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.088 | vctl_back |  | 0 |
| 0.012 | calibrated |  | 0 |
| 1.012 | availability |  | 0 |
| 6.012 | microsleep |  | 1000 |
| 8.012 | sleep |  | 3000 |
| 11.012 | unresponsive |  | 6000 |
| 14.012 | ef_requested |  | 3000 |
| 14.052 | ef_engaged |  | 39 |
| 24.232 | standstill |  | 10220 |
| 40.192 | availability |  | 0 |
