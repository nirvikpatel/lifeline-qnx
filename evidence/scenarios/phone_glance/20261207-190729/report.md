# Scenario phone_glance: PASS

Run 20261207-190729. Driver looks down at a phone for 5 s (gaze zone lap/phone), then back to the road.

- Requirements: 4.2
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 20 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| distraction warning 3.0-4.0 s after the gaze left the road | pass | long_distraction 3.005 s after ai:5 (window 3..4 s) |
| no escalation | pass | none of unresponsive, ef_requested |
| back to monitoring | pass | final state MONITORING (expected MONITORING) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.101 | vctl_back |  | 0 |
| 0.019 | calibrated |  | 0 |
| 1.019 | availability |  | 0 |
| 8.019 | long_distraction |  | 3000 |
| 10.159 | state | MONITORING | 0 |
| 20.199 | availability |  | 0 |
