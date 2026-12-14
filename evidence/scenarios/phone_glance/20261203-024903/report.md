# Scenario phone_glance: PASS

Run 20261203-024903. Driver looks down at a phone for 5 s (gaze zone lap/phone), then back to the road.

- Requirements: 4.2
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 20 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| distraction warning 3.0-4.0 s after the gaze left the road | pass | long_distraction 3.007 s after ai:5 (window 3..4 s) |
| no escalation | pass | none of unresponsive, ef_requested |
| back to monitoring | pass | final state MONITORING (expected MONITORING) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.084 | vctl_back |  | 0 |
| 0.016 | calibrated |  | 0 |
| 1.016 | availability |  | 0 |
| 8.016 | long_distraction |  | 3000 |
| 10.156 | state | MONITORING | 0 |
| 20.196 | availability |  | 0 |
