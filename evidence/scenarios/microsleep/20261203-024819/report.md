# Scenario microsleep: PASS

Run 20261203-024819. Eyes closed for 1.5 s once.

- Requirements: 4.6
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 15 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| microsleep recorded after 1.0 s | pass | microsleep 1.015 s after ai:5 (window 1..1.1 s) |
| no sleep classification | pass | none of sleep, unresponsive |
| back to monitoring | pass | final state MONITORING (expected MONITORING) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.078 | vctl_back |  | 0 |
| 0.022 | calibrated |  | 0 |
| 1.022 | availability |  | 0 |
| 6.022 | microsleep |  | 1000 |
| 6.562 | state | MONITORING | 0 |
| 15.202 | availability |  | 0 |
