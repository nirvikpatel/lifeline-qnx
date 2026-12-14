# Scenario cam_microsleep: PASS

Run 20261214-152412. Real camera AI (recorded clips attentive + microsleep): eyes closed for about 2.7 s once.

- Requirements: 3.1, 4.6
- Driver-state input: recorded clip through camrx + dsm_ai: /tmp/lfclips/cam_microsleep.lfc
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 54 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| microsleep 1.0 s after the first closed frame (clip 35.25 s) | pass | microsleep 1.071 s after clip:35.25 (window 0.9..1.3 s) |
| no sleep classification | pass | none of sleep, unresponsive, ef_requested |
| back to monitoring | pass | final state MONITORING (expected MONITORING) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.064 | vctl_back |  | 0 |
| 2.196 | availability |  | 0 |
| 31.216 | calibrated |  | 0 |
| 36.936 | microsleep |  | 1007 |
| 38.796 | state | MONITORING | 0 |
| 50.956 | availability |  | 0 |
