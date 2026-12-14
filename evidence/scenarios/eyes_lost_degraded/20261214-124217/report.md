# Scenario eyes_lost_degraded: PASS

Run 20261214-124217. Eyes cannot be measured from 5 s (eye confidence 0.1); at 10 s the driver looks at the phone with the head.

- Requirements: 5.2
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 20 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| degraded head-only after 2 s | pass | availability 1 2029.0 ms after ai:5 (limit 2150 ms, 20 ms sampling) |
| head-pose distraction detection continues | pass | long_distraction 3.016 s after ai:10 (window 3..3.2 s) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.074 | vctl_back |  | 0 |
| 0.026 | calibrated |  | 0 |
| 1.026 | availability |  | 0 |
| 7.026 | availability |  | 0 |
| 13.026 | long_distraction |  | 3000 |
| 15.146 | state | MONITORING | 0 |
| 20.206 | availability |  | 0 |
