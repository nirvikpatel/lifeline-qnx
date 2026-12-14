# Scenario vctl_killed_during_ef: PASS

Run 20261214-143539. vctl is killed 3 s into the emergency stop; fallback_brake must take over and stop the car; SLM restarts vctl. The Emergency Function moves onto the hard shoulder before stopping (ef_shoulder = 1, ef_region = eu).

- Requirements: 8.1, 8.4, 9.6
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 40 s
- Faults: t=17 s kill_vctl: `slay -f vctl`
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| fallback_brake commands the car within 60 ms + 20 ms | pass | command source 2 45 ms after fault:kill_vctl (limit 80 ms, 20 ms sampling) |
| SLM restarted vctl | pass | vctl pid 403406877 before the fault, 403554306 at the end (restarted by SLM) |
| car stopped, hazards on, brake hold | pass | final speed 0.00 km/h, hazards 1, brake hold 1, doors 1 |
| stopped on the hard shoulder (EU profile, right) | pass | stopped on the hard shoulder (EU): final offset -3.00 m (target -3.00 m ± 0.3), max beyond target 0.08 m |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.076 | vctl_back |  | 0 |
| 0.024 | calibrated |  | 0 |
| 1.024 | availability |  | 0 |
| 6.024 | microsleep |  | 1000 |
| 8.024 | sleep |  | 3000 |
| 11.024 | unresponsive |  | 6000 |
| 14.044 | ef_requested |  | 3019 |
| 14.084 | ef_engaged |  | 40 |
| 17.084 | vctl_lost |  | 0 |
| 18.064 | vctl_back |  | 0 |
| 25.844 | standstill |  | 11800 |
| 40.204 | availability |  | 0 |
