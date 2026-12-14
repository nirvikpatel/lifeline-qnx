# Live happy path (Task 10): run 20261208-131825

Real camera (phone via LiteCam) -> camsend -> camrx + dsm_ai -> supervisor -> vctl -> vehsim -> ecall -> MOCK emergency centre. Assisted Mode at 90 km/h from scripted driver input (bin/lfinput -a).
Times are seconds after the start; the person acted on beeps at the listed times. Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high.

| Check | Result | Measured |
|---|---|---|
| distraction warning after the phone glance | pass | long_distraction 4.996 s after t:35 (window 2.9..5.5 s) |
| microsleep after the short eye closure | **FAIL** | microsleep 6.856 s after t:50 (window 0.9..3.5 s) |
| sleep after the final eye closure | **FAIL** | sleep never happened after t:60 |
| unresponsive after the final eye closure | **FAIL** | unresponsive 1.796 s after t:60 (window 5.9..8.0 s) |
| EF requested <= 5.0 s after the distinct warning phase started | pass | ef_requested 3.020 s after event:unresponsive (window 2.9..5 s) |
| deceleration <= 3.0 m/s^2 | pass | max deceleration during the stop 3.00 m/s^2 (limit 3) |
| lane kept during the stop | pass | max abs lane offset during the stop 0.002 m (limit 0.5 m) |
| car stopped, hazards on, brake hold | pass | final speed 0.00 km/h, hazards 1, brake hold 1, doors 1 |
| emergency record acknowledged within 1 s of standstill | pass | record acknowledged 22 ms after the standstill notification (limit 1000 ms) |
| vctl deadline misses | pass | 0 deadline misses in 4558 cycles (sampled lateness max 2.53 ms) |

## Supervisor events

| t (s) | event | detail | value |
|---|---|---|---|
| -1.084 | vctl_back |  | 0 |
| 1.116 | availability |  | 0 |
| 30.116 | calibrated |  | 0 |
| 34.116 | long_distraction |  | 3067 |
| 35.856 | state | MONITORING | 0 |
| 37.796 | microsleep |  | 1001 |
| 39.916 | state | MONITORING | 0 |
| 39.996 | long_distraction |  | 3065 |
| 40.196 | state | MONITORING | 0 |
| 41.456 | microsleep |  | 1000 |
| 42.376 | state | MONITORING | 0 |
| 42.396 | short_distractions |  | 10187 |
| 42.576 | state | MONITORING | 0 |
| 52.316 | long_distraction |  | 3001 |
| 54.776 | state | MONITORING | 0 |
| 56.856 | microsleep |  | 1066 |
| 58.856 | sleep |  | 3066 |
| 61.796 | unresponsive |  | 6000 |
| 64.816 | ef_requested |  | 3019 |
| 64.856 | ef_engaged |  | 40 |
| 74.696 | standstill |  | 9880 |
| 83.516 | availability |  | 0 |
| 85.456 | availability |  | 0 |
| 88.156 | availability |  | 0 |
