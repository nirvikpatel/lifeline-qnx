# Scenario driver_responds: PASS

Run 20261214-153213. Driver is unresponsive, then opens the eyes and presses I'm OK 1.5 s into the distinct warning phase.

- Requirements: 4.9
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a -k 12.5:0.4`, duration 25 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| driver response recorded | pass | driver_response 1.500 s after event:unresponsive (window -..2 s) |
| no EF | pass | none of ef_requested |
| back to monitoring | pass | final state MONITORING (expected MONITORING) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.075 | vctl_back |  | 0 |
| 0.025 | calibrated |  | 0 |
| 1.025 | availability |  | 0 |
| 6.025 | microsleep |  | 1000 |
| 8.025 | sleep |  | 3000 |
| 11.025 | unresponsive |  | 6000 |
| 12.525 | driver_response |  | 0 |
| 25.205 | availability |  | 0 |
