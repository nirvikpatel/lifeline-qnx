# Live happy path (Task 10): run 20261208-132025

Real camera (phone via LiteCam) -> camsend -> camrx + dsm_ai -> supervisor -> vctl -> vehsim -> ecall -> MOCK emergency centre. Assisted Mode at 90 km/h from scripted driver input (bin/lfinput -a).
Times are seconds after the start; the person acted on beeps at the listed times. Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high.

| Check | Result | Measured |
|---|---|---|
| distraction warning after the phone glance | **FAIL** | long_distraction 8.878 s after t:35 (window 2.9..5.5 s) |
| microsleep after the short eye closure | **FAIL** | microsleep never happened after t:50 |
| sleep after the final eye closure | **FAIL** | sleep never happened after t:60 |
| unresponsive after the final eye closure | **FAIL** | unresponsive never happened after t:60 |
| EF requested <= 5.0 s after the distinct warning phase started | pass | ef_requested 3.020 s after event:unresponsive (window 2.9..5 s) |
| deceleration <= 3.0 m/s^2 | pass | max deceleration during the stop 3.00 m/s^2 (limit 3) |
| lane kept during the stop | pass | max abs lane offset during the stop 0.000 m (limit 0.5 m) |
| car stopped, hazards on, brake hold | pass | final speed 0.00 km/h, hazards 1, brake hold 1, doors 1 |
| emergency record acknowledged within 1 s of standstill | pass | record acknowledged 14 ms after the standstill notification (limit 1000 ms) |
| vctl deadline misses | pass | 0 deadline misses in 4559 cycles (sampled lateness max 2.51 ms) |

## Supervisor events

| t (s) | event | detail | value |
|---|---|---|---|
| -1.082 | vctl_back |  | 0 |
| 1.078 | availability |  | 0 |
| 3.018 | availability |  | 0 |
| 6.538 | availability |  | 0 |
| 8.998 | availability |  | 0 |
| 15.898 | availability |  | 0 |
| 30.078 | calibrated |  | 0 |
| 31.138 | microsleep |  | 1065 |
| 32.878 | state | MONITORING | 0 |
| 38.738 | microsleep |  | 1064 |
| 39.079 | state | MONITORING | 0 |
| 40.618 | microsleep |  | 1067 |
| 41.018 | state | MONITORING | 0 |
| 43.878 | long_distraction |  | 3002 |
| 46.938 | unresponsive |  | 0 |
| 49.958 | ef_requested |  | 3019 |
| 49.998 | ef_engaged |  | 40 |
| 54.798 | availability |  | 0 |
| 56.398 | availability |  | 0 |
| 59.859 | standstill |  | 9901 |
| 88.098 | availability |  | 0 |
