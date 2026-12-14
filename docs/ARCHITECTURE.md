# Architecture

## Processes (final values, from `system/slm-lifeline.xml` and `pidin` on the VM)

| Process | User ID | Scheduling | Period / trigger | Role | SLM restart |
|---|---|---|---|---|---|
| vehsim | 1100 | FIFO 60 physics; resmgr threads at the client's priority; FIFO 24 driver inputs | 10 ms | simulated car, `/dev/lifeline/vehicle` | no (it is the plant) |
| fallback_brake | 1102 | FIFO 55 | 20 ms, half a period after vctl | last-resort stop during the EF | yes |
| vctl | 1101 | FIFO 50 | 20 ms, deadline 20 ms | Assisted Mode, Emergency Function (latched) | yes |
| supervisor | 1103 | FIFO 45 (state resmgr thread FIFO 10) | 20 ms + messages | driver-state machine, availability | yes |
| ecall | 1104 | FIFO 26 | pulse on standstill | emergency record to the mock centre | yes |
| camrx | 1105 | FIFO 22 | network / replay | frame ring writer | yes |
| dsm_ai | 1106 | SCHED_SPORADIC 18, low 6, 60 ms per 100 ms | pulse per frame | perception (untrusted) | yes |
| bridge | 1107 | FIFO 10 | 100 ms | dashboard, read-only | yes |

io-sock (the network stack) runs at priority 21 on this image, so camrx, ecall, bridge and ssh depend on it and
stop while something above 21 saturates both vCPUs. The safety path (vehsim, fallback_brake, vctl, supervisor)
does not use the network.

## Message rule

A process sends (blocking) messages only to a server of equal or higher priority:
dsm_ai (18) -> supervisor (45) -> vctl (50) -> vehsim (60); ecall (26) and bridge (10) -> supervisor.
Higher-priority servers notify lower-priority clients with registered pulses (`MsgDeliverEvent`): camrx ->
dsm_ai on every frame, supervisor -> ecall at standstill. The supervisor's send to vctl and the bridge's send to
the supervisor have 10-20 ms `TimerTimeout` limits.

## Data paths

- `/lifeline_frames`: 4-slot ring (1280x720x3 per slot), written by camrx; dsm_ai copies the newest slot.
- `/lifeline_vehicle`: vehicle state every 10 ms (position, speed, lane offset and heading error from the
  simulated lane sensor, lead car, lamps, command source, driver inputs).
- `/lifeline_vctl`: vctl status every cycle (phase, heartbeat, lateness, pid/chid) plus a lateness histogram.
- `/lifeline_proc_<name>`: one per process, written once by the process itself after it owns its name
  (`lf_proc_announce` in `common/lf_ipc.c`): pid, user ID, scheduling policy and priority (SCHED_SPORADIC budget
  and period for dsm_ai). Non-root processes cannot read other user IDs' entries in `/proc`, so this is how the
  read-only dashboard shows the process ladder; it checks liveness with `kill(pid, 0)` (EPERM = alive, ESRCH = gone).
- Every region has one writer and a sequence lock (`common/lf_shm.c`); readers retry instead of blocking it.
  Readers map the regions read-only.

## Authority

- Only vctl's and fallback_brake's user IDs may command the car: vehsim checks the effective user ID of every
  `DCMD_LF_ACTUATE` client with `ConnectClientInfo`, and the claimed source must match it.
- Arbitration in vehsim: fallback_brake latches after its takeover flag; otherwise a fresh vctl command
  (< 100 ms); otherwise the driver. A latched fallback that goes silent still brakes and holds.
- dsm_ai and bridge run with abilities denied and locked: privileged priority, spawn, fork, physical memory, I/O.

## Failure handling (measured in `evidence/scenarios/`)

| Fault | Detection | Response |
|---|---|---|
| dsm_ai dies or stalls | supervisor: no result newer than 250 ms | monitoring-unavailable telltale; no new escalation; an engaged EF continues |
| vctl dies during the EF | fallback_brake: `_PULSE_CODE_COIDDEATH` on its connection to vctl's channel; or 3 missed heartbeats | fallback_brake takes over (about 30 ms), stops in lane; SLM restarts vctl, which stays idle |
| vctl dies outside the EF | fallback_brake and supervisor | no intervention; "emergency stop unavailable" telltale; SLM restart |
| CPU overload below the supervisor | none needed | safety path keeps its deadlines (0 misses); network-dependent processes pause |
| bridge dies | SLM | restart; no effect on the stop or the emergency record |
| forged actuator command | vehsim credential check | EPERM, counted, logged |

## Death detection choice (Task 7.4)

`procmgr_event_notify(PROCMGR_EVENT_PROCESS_DEATH)` was tried first: it reports deaths without the pid and did not
fire before the shell reaped vctl. The final design attaches a connection to vctl's own channel (pid and chid are
published in `/lifeline_vctl`); `ConnectAttach` sends no message, so it cannot block on a hung vctl, and the
kernel delivers `_PULSE_CODE_COIDDEATH` when vctl's process ends. Measured: takeover 8.6 ms after vctl's last
heartbeat (heartbeat-only: 70.5 ms).
