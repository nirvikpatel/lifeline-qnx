# Scenario cam_phone_glance_owl: PASS

Run 20261214-152732. Real camera AI (recorded clips attentive + owl_phone): head turned down to a phone for about 5 s, then back to the road.

- Requirements: 3.1, 4.2
- Driver-state input: recorded clip through camrx + dsm_ai: /tmp/lfclips/cam_phone_glance_owl.lfc
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 54 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| distraction warning 3-4 s (NCAP) after the gaze left the road for good (clip 35.53 s; low-confidence frames with the head far down are not counted) | pass | long_distraction 3.459 s after clip:35.53 (window 2.9..4.0 s) |
| no escalation | pass | none of microsleep, unresponsive, ef_requested |
| back to monitoring | pass | final state MONITORING (expected MONITORING) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.070 | vctl_back |  | 0 |
| 2.210 | availability |  | 0 |
| 31.150 | calibrated |  | 0 |
| 38.550 | availability |  | 0 |
| 39.610 | long_distraction |  | 3015 |
| 42.410 | state | MONITORING | 0 |
| 42.890 | availability |  | 0 |
| 50.970 | availability |  | 0 |
