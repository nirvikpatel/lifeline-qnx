# Scenario forged_actuator: PASS

Run 20261203-024646. A process under the bridge's user ID tries to command the car 50 times (claims to be vctl).

- Requirements: 9.4
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a`, duration 15 s
- Faults: t=5 s forge: `on -u 1107 bin/forge_actuator -n 50`
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| all 50 forged commands rejected | pass | fault output contains '0 accepted, 50 rejected' |
| vctl deadline misses | pass | 0 deadline misses in 858 cycles (sampled lateness max 1.58 ms) |
| still monitoring | pass | final state MONITORING (expected MONITORING) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.078 | vctl_back |  | 0 |
| 0.022 | calibrated |  | 0 |
| 1.022 | availability |  | 0 |
| 15.202 | availability |  | 0 |
