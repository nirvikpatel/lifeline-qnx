# Scenario cam_microsleep: PASS

Run 20261214-123344. Real camera AI (recorded clips attentive + microsleep): eyes closed for about 2.7 s once.

- Requirements: 3.1, 4.6
- Driver-state input: recorded clip through camrx + dsm_ai: /tmp/lfclips/cam_microsleep.lfc
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 54 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| microsleep 1.0 s after the first closed frame (clip 35.25 s) | pass | microsleep 1.073 s after clip:35.25 (window 0.9..1.3 s) |
| no sleep classification | pass | none of sleep, unresponsive, ef_requested |
| back to monitoring | pass | final state MONITORING (expected MONITORING) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.070 | vctl_back |  | 0 |
| 2.270 | availability |  | 0 |
| 31.270 | calibrated |  | 0 |
| 36.950 | microsleep |  | 1007 |
| 38.810 | state | MONITORING | 0 |
| 50.950 | availability |  | 0 |
