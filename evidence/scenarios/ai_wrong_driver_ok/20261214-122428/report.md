# Scenario ai_wrong_driver_ok: PASS

Run 20261214-122428. The AI is confidently wrong: it reports closed eyes (confidence 0.9) for the whole run while the driver is fine. The driver presses I'm OK 1.5 s into the distinct warning phase with the AI still reporting closed eyes. The button alone cancels the stop; the supervisor keeps monitoring and warns again instead of trusting the driver forever.

- Requirements: 4.9, 5.1
- Driver-state input: scripted AI results (bin/fake_ai, not the camera AI)
- vehsim: `-v 90 -g 80 -L 85`, driver inputs: `-a -k 12.5:0.4`, duration 18 s
- Faults: none
- Environment: QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high

| Check | Result | Measured |
|---|---|---|
| I'm OK accepted while the AI still reports closed eyes | pass | driver_response 1.500 s after event:unresponsive (window -..2 s) |
| no emergency stop | pass | none of ef_requested |
| monitoring continues: microsleep warning again 1.0 s later | pass | microsleep 0.960 s after event:driver_response (window 0.9..1.3 s) |
| vctl deadline misses | pass | 0 deadline misses in 1008 cycles (sampled lateness max 1.34 ms) |

## Supervisor events (ms after start)

| t | event | detail | value |
|---|---|---|---|
| -1.094 | vctl_back |  | 0 |
| 0.026 | calibrated |  | 0 |
| 1.026 | availability |  | 0 |
| 6.026 | microsleep |  | 1000 |
| 8.026 | sleep |  | 3000 |
| 11.026 | unresponsive |  | 6000 |
| 12.526 | driver_response |  | 0 |
| 13.486 | microsleep |  | 1000 |
| 15.486 | sleep |  | 3000 |
| 18.206 | availability |  | 0 |
