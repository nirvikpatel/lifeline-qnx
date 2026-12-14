# Scenario bridge_killed: PASS

Run 20261214-152250. The dashboard server is killed during the warning phase; the stop and the emergency record must not depend on it. The Emergency Function moves onto the hard shoulder before stopping (ef_shoulder = 1, ef_region = eu).

- Requirements: 6.4, 9.6, 10.4
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 40 s
- Faults: t=10 s kill_bridge: `slay -f bridge`
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| SLM restarted bridge | pass | bridge pid 421056545 before the fault, 421195809 at the end (restarted by SLM) |
| emergency record acknowledged within 1 s of standstill | pass | record acknowledged 31 ms after the standstill notification (limit 1000 ms) |
| car stopped, hazards on, brake hold | pass | final speed 0.00 km/h, hazards 1, brake hold 1, doors 1 |
| stopped on the hard shoulder (EU profile, right) | pass | stopped on the hard shoulder (EU): final offset -3.00 m (target -3.00 m ± 0.3), max beyond target 0.04 m |
| vctl deadline misses | pass | 0 deadline misses in 2108 cycles (sampled lateness max 2.73 ms) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.076 | vctl_back |  | 0 |
| 0.024 | calibrated |  | 0 |
| 1.024 | availability |  | 0 |
| 6.024 | microsleep |  | 1000 |
| 8.024 | sleep |  | 3000 |
| 11.024 | unresponsive |  | 6000 |
| 14.024 | ef_requested |  | 3000 |
| 14.064 | ef_engaged |  | 39 |
| 28.244 | standstill |  | 14219 |
| 40.204 | availability |  | 0 |
