# Scenario cam_phone_glance_lizard: PASS

Run 20261214-123511. Real camera AI (recorded clips attentive + lizard_phone): eyes only down to a phone for about 5 s, head still, then back to the road.

- Requirements: 3.1, 3.3, 4.2
- Driver-state input: recorded clip through camrx + dsm_ai: /tmp/lfclips/cam_phone_glance_lizard.lfc
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 54 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| distraction warning 3-4 s (NCAP) after the gaze left the road for good (clip 35.65 s) | pass | long_distraction 3.207 s after clip:35.65 (window 2.9..4.0 s) |
| no escalation | pass | none of microsleep, unresponsive, ef_requested |
| back to monitoring | pass | final state MONITORING (expected MONITORING) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.066 | vctl_back |  | 0 |
| 2.194 | availability |  | 0 |
| 31.194 | calibrated |  | 0 |
| 39.474 | long_distraction |  | 3056 |
| 41.934 | state | MONITORING | 0 |
| 50.954 | availability |  | 0 |
