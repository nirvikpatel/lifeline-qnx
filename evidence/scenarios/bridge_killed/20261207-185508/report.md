# Scenario bridge_killed: PASS

Run 20261207-185508. The dashboard server is killed during the warning phase; the stop and the emergency record must not depend on it.

- Requirements: 6.4, 9.6, 10.4
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 40 s
- Faults: t=10 s kill_bridge: `slay -f bridge`
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| SLM restarted bridge | pass | bridge pid 227942433 before the fault, 228081697 at the end (restarted by SLM) |
| emergency record acknowledged within 1 s of standstill | pass | record acknowledged 4 ms after the standstill notification (limit 1000 ms) |
| car stopped, hazards on, brake hold | pass | final speed 0.00 km/h, hazards 1, brake hold 1, doors 1 |
| lane kept during the stop | pass | max abs lane offset during the stop 0.000 m (limit 0.5 m) |
| vctl deadline misses | pass | 0 deadline misses in 2108 cycles (sampled lateness max 1.76 ms) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.089 | vctl_back |  | 0 |
| 0.031 | calibrated |  | 0 |
| 1.031 | availability |  | 0 |
| 6.031 | microsleep |  | 1000 |
| 8.031 | sleep |  | 3000 |
| 11.031 | unresponsive |  | 6000 |
| 14.031 | ef_requested |  | 3000 |
| 14.071 | ef_engaged |  | 40 |
| 24.231 | standstill |  | 10200 |
| 40.211 | availability |  | 0 |
