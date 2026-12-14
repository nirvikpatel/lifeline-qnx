# Scenario glances_under_tolerance: PASS

Run 20261214-153438. 2.0 s at the phone, one 67 ms frame back on the road (under the 100 ms glance tolerance), 1.5 s more at the phone: the timer must not reset.

- Requirements: 4.4
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 20 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| warning at 3.0 s total (no reset) | pass | long_distraction 3.019 s after ai:5 (window 3..3.2 s) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.087 | vctl_back |  | 0 |
| 0.033 | calibrated |  | 0 |
| 1.033 | availability |  | 0 |
| 8.033 | long_distraction |  | 3000 |
| 8.753 | state | MONITORING | 0 |
| 20.213 | availability |  | 0 |
