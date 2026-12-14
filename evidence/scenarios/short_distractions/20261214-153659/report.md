# Scenario short_distractions: PASS

Run 20261214-153659. Four 2.5 s glances at the infotainment screen with 1 s on the road in between: 10 s off-road within 30 s.

- Requirements: 4.3
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 25 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| short-distraction warning when 10 s is reached | pass | short_distractions 12.945 s after ai:5 (window 12.9..13.3 s) |
| no long-distraction warning (each glance < 3 s) | pass | none of long_distraction |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.084 | vctl_back |  | 0 |
| 0.016 | calibrated |  | 0 |
| 1.016 | availability |  | 0 |
| 17.956 | short_distractions |  | 10032 |
| 18.156 | state | MONITORING | 0 |
| 25.196 | availability |  | 0 |
