# Scenario vctl_killed_during_ef: PASS

Run 20261214-124912. vctl is killed 3 s into the emergency stop; fallback_brake must take over and stop the car; SLM restarts vctl.

- Requirements: 8.1, 8.4, 9.6
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 40 s
- Faults: t=17 s kill_vctl: `slay -f vctl`
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| fallback_brake commands the car within 60 ms + 20 ms | pass | command source 2 28 ms after fault:kill_vctl (limit 80 ms, 20 ms sampling) |
| SLM restarted vctl | pass | vctl pid 393531421 before the fault, 393670685 at the end (restarted by SLM) |
| car stopped, hazards on, brake hold | pass | final speed 0.00 km/h, hazards 1, brake hold 1, doors 1 |
| lane kept during the stop | pass | max abs lane offset during the stop 0.000 m (limit 0.5 m) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.076 | vctl_back |  | 0 |
| 0.024 | calibrated |  | 0 |
| 1.024 | availability |  | 0 |
| 6.024 | microsleep |  | 1000 |
| 8.024 | sleep |  | 3000 |
| 11.024 | unresponsive |  | 6000 |
| 14.044 | ef_requested |  | 3020 |
| 14.084 | ef_engaged |  | 39 |
| 17.104 | vctl_lost |  | 0 |
| 18.064 | vctl_back |  | 0 |
| 23.464 | standstill |  | 9419 |
| 40.204 | availability |  | 0 |
