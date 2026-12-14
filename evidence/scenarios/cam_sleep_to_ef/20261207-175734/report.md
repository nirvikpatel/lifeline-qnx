# Scenario cam_sleep_to_ef: PASS

Run 20261207-175734. Real camera AI (recorded clips attentive + head_drop): the driver closes the eyes and the head drops; microsleep, sleep, unresponsive, distinct warning phase, Emergency Function, standstill, emergency record.

- Requirements: 3.1, 4.6, 4.7, 4.8, 7.2, 7.5, 10.1
- Driver-state input: recorded clip through camrx + dsm_ai: /tmp/lfclips/cam_sleep_to_ef.lfc
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 68 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| microsleep 1.0 s after the first closed frame (clip 35.53 s) | pass | microsleep 1.111 s after clip:35.53 (window 0.9..1.3 s) |
| sleep 3.0 s after the first closed frame | pass | sleep 3.111 s after clip:35.53 (window 2.9..3.3 s) |
| unresponsive 6.0 s after the first closed frame | pass | unresponsive 6.111 s after clip:35.53 (window 5.9..6.3 s) |
| EF requested <= 5.0 s after the distinct warning phase started | pass | ef_requested 3.020 s after event:unresponsive (window 2.9..5 s) |
| deceleration <= 3.0 m/s^2 | pass | max deceleration during the stop 3.00 m/s^2 (limit 3) |
| lane kept during the stop | pass | max abs lane offset during the stop 0.000 m (limit 0.5 m) |
| car stopped, hazards on, brake hold | pass | final speed 0.00 km/h, hazards 1, brake hold 1, doors 1 |
| emergency record acknowledged within 1 s of standstill | pass | record acknowledged 19 ms after the standstill notification (limit 1000 ms) |
| vctl deadline misses | pass | 0 deadline misses in 3507 cycles (sampled lateness max 2.78 ms) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.066 | vctl_back |  | 0 |
| 2.174 | availability |  | 0 |
| 31.114 | calibrated |  | 0 |
| 37.254 | microsleep |  | 1065 |
| 39.254 | sleep |  | 3060 |
| 42.254 | unresponsive |  | 6058 |
| 45.274 | ef_requested |  | 3020 |
| 45.314 | ef_engaged |  | 39 |
| 50.954 | availability |  | 0 |
| 55.174 | standstill |  | 9899 |
