# Lifeline

**Research demo for the QNX Global Hackathon 2026 (Automotive & Mobility). Simulated vehicle. Not a safety
product, not certified, not a medical device.**

Lifeline watches the driver through a camera. It warns on distraction, microsleep and sleep. If the driver stops
responding, the simulated car switches on the hazard lights, moves onto the hard shoulder (EU, US or UK road
profile), keeps its distance to the car ahead, stops, unlocks the doors and sends an eCall-style record to a mock
emergency centre.

The point is the architecture: the driver-monitoring AI is untrusted and runs on the same QNX OS 8.0 computer as
the code that stops the car. QNX keeps them apart, and the repository measures that the car still stops when the
AI dies, when the controller dies in the middle of the lane change, and when the CPU is overloaded.

- **Demo video (under 3 min):** https://www.youtube.com/watch?v=kExAqGgczuY
- **Diagrams:** https://lifeline-qnx.pages.dev
- **All measured results:** [docs/EVIDENCE.md](docs/EVIDENCE.md) · [evidence/scenarios/summary.md](evidence/scenarios/summary.md)

| | |
|---|---|
| QNX version | QNX OS 8.0.0 (QNX Everywhere, non-commercial licence) |
| Target | QNX OS 8.0 x86_64 VM in VMware Workstation Pro (2 vCPU, 4 GB), made with `mkqnximage --type=vmware`. Tested on VMware only; QEMU and Raspberry Pi 5 are untested |
| Toolchain | QNX SDP 8.0 on Windows 11: `qcc`/`q++` 12.2 (`gcc_ntox86_64`, `gcc_ntox86_64_cxx`), CMake + Ninja (`cmake/qnx-x86_64.cmake`) |
| Host tools | Python 3.11+, OpenSSH, a webcam (optional) |

## Check the results without installing QNX

Every run on the QNX VM is committed under `evidence/`:

- `evidence/scenarios/summary.md`: 20 of 20 fault scenarios pass, each linked to its report (checks, pass windows,
  supervisor event log), its 20 ms recording (`run_timing.csv`) and the process logs.
- `evidence/scenarios/vctl_killed_during_ef/<run>/lifeline_fallback.log`: the backup brake's own log of the kernel
  death pulse and the takeover.
- `evidence/scenarios/cpu_overload_during_ef/<run>/trace_summary.md`: kernel scheduling trace under overload
  (raw `trace.kev` next to it).
- `evidence/timing/`: the 10-minute control-loop runs (30,000 cycles each).

## Honest positioning

Emergency stops for unresponsive drivers already ship: Mercedes-Benz Active Emergency Stop Assist, Toyota
Emergency Driving Stop System, Volvo EX90 (camera-based). Lifeline does not invent the function. It is an open,
measurable reference for running an untrusted AI driver monitor next to the vehicle controller on one central
computer. Thresholds come from the Euro NCAP Driver Engagement protocol and EU Regulation 2023/2590 (ADDW); see
`config/lifeline.conf` for each value and its source.

## Architecture

```mermaid
flowchart LR
  subgraph Host["Windows 11 laptop"]
    CAM[camsend.py webcam] --- DRV[drive.py keyboard] --- UI[browser dashboard] --- PSAP[psap_mock.py MOCK]
  end
  subgraph QNX["QNX OS 8.0 x86_64 VM, 2 vCPU"]
    CAMRX[camrx FIFO 22] -->|shm ring + pulse| AI[dsm_ai SPORADIC 18/6]
    AI -->|MsgSend DSM_RESULT| SUP[supervisor FIFO 45<br/>/dev/lifeline/state]
    SUP -->|MsgSend VCTL_REQUEST| VCTL[vctl FIFO 50]
    VCTL -->|devctl ACTUATE| SIM[vehsim FIFO 60<br/>/dev/lifeline/vehicle]
    FB[fallback_brake FIFO 55] -->|devctl ACTUATE takeover| SIM
    SIM -->|shm| SUP & VCTL & FB
    VCTL -->|shm heartbeat| FB
    SUP -.->|pulse stopped| EC[ecall FIFO 26]
    BR[bridge FIFO 10, read-only]
  end
  CAM -->|TCP 5600 JPEG| CAMRX
  DRV -->|TCP 5601| SIM
  BR -->|HTTP/WebSocket 8080| UI
  EC -->|TCP 9000 JSON| PSAP
```

Processes only send messages to servers of equal or higher priority; lower-priority processes are notified with
pulses; bulk data moves through shared memory with sequence locks. Details: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Where QNX is used

| QNX feature | Where | What it does |
|---|---|---|
| Named servers, `MsgSend`/`MsgReceive`/`MsgReply` | `common/lf_ipc.c` `lf_server_attach`, `lf_server_receive`; `supervisor/main.c` `main`; `vctl/main.c` `main` | AI results to the supervisor, EF requests to vctl, snapshots to ecall and bridge |
| Registered events, `MsgDeliverEvent`, pulses | `camrx/main.c` `notify_subscriber`; `dsm_ai/main.cpp` `subscribe`; `ecall/main.c` `subscribe` | camrx and the supervisor notify lower-priority processes without ever blocking on them |
| Send timeouts (`TimerTimeout`) | `supervisor/main.c` `send_vctl`; `bridge/main.c` `build_json` | a hung vctl or supervisor cannot block the caller |
| Resource managers (`resmgr_attach`, iofunc) | `vehsim/main.c` `io_devctl`, `io_read`; `supervisor/main.c` `io_read` | `/dev/lifeline/vehicle` actuator interface; `cat /dev/lifeline/state` |
| Client credentials (`ConnectClientInfo`) | `vehsim/main.c` `io_devctl` | only the vctl and fallback_brake user IDs may command the car |
| Periodic pulse timers, absolute re-arm on `CLOCK_MONOTONIC` | `common/lf_ipc.c` `lf_period_init`, `lf_period_tick` | 10 ms plant, 20 ms supervisor, vctl and fallback_brake loops with lateness measurement |
| SCHED_FIFO priorities, SCHED_SPORADIC budget | `common/lf_ipc.c` `lf_set_fifo`; `dsm_ai/main.cpp` `set_sporadic`; `system/slm-lifeline.xml` | AI capped at 60 ms per 100 ms below every safety process |
| Fixed-priority channel (`_NTO_CHF_FIXED_PRIORITY`) | `dsm_ai/main.cpp` `main` | frame pulses do not change the sporadic thread's priority |
| Kernel death notification (`_NTO_CHF_COID_DISCONNECT`, `_PULSE_CODE_COIDDEATH`) | `fallback_brake/main.c` `main` | fallback_brake learns of vctl's death within milliseconds |
| Shared memory (`shm_open`/`mmap`) + sequence locks | `common/lf_shm.c` `lf_seq_read`, `lf_shm_create`; `common/lf_ring.c` | frame ring, vehicle state, vctl heartbeat; readers never block writers |
| System Launch and Monitor (SLM) | `system/slm-lifeline.xml`, `system/start.sh` | start order, user IDs, priorities, abilities, restart on crash |
| procnto abilities | `system/slm-lifeline.xml` (`SLM:ability`) | dsm_ai and bridge cannot raise priority, spawn, fork, map physical memory or do I/O privileged operations |
| slog2 | `common/lf_log.c` `lf_log` | logging from every process (`slog2info`) |
| tracelogger / traceprinter | `tools/scenario.py` (trace in `cpu_overload_during_ef`), `tools/trace_summary.py` | kernel scheduling trace of an emergency stop under CPU overload |

## Results

All numbers below come from `docs/EVIDENCE.md`, generated by `python tools/report.py` from runs of the scripts in
`tools/` on this environment: QNX OS 8.0 in VMware Workstation Pro (2 vCPU, 4 GB) on Windows 11 Home, Dell Latitude
3480 (i5-7200U). A VM is not a real-time platform; the relevant deadlines here are milliseconds to seconds.

- **vctl, 10-minute runs, 30,000 cycles each:** idle p99 release lateness 0.95 ms (max 2.2 ms); with a CPU hog on
  both vCPUs at FIFO 40, p99 2.65 ms (max 3.2 ms). **0 deadline misses** in both.
- **Scenarios: 20 of 20 pass** (`evidence/scenarios/summary.md`, runs of 2026-12-14), including:
  - distraction warning 3.01 s after the gaze left the road (pass window 3.0 to 4.0 s);
  - EF requested 3.00 s after the distinct warning phase started (limit 5.0 s), engaged 40 ms later;
  - **stopped on the hard shoulder**: EU profile at -3.00 m (target -3.00 m), US profile at -3.35 m (target
    -3.35 m); at 45 km/h, below `ef_shoulder_min_kmh`, it stops in lane;
  - **vctl killed during the stop, 1.0 m into the lane change: fallback_brake commanding the car 28 ms later**
    (20 ms sampling; its log: kernel death pulse, takeover 16.8 ms after vctl's last heartbeat), finishes the move
    and stops on the shoulder;
  - **AI killed during the stop: monitoring-unavailable 194 ms after its last result**, stop continued to standstill;
  - **AI confidently wrong** (reports closed eyes at confidence 0.9 while the driver is awake): the I'm OK button
    alone cancels the stop, and the supervisor warns again 0.96 s later instead of trusting the driver forever
    (`ai_wrong_driver_ok`);
  - 50 forged actuator commands from another user ID: all rejected;
  - emergency record acknowledged by the mock centre 10 ms after the standstill notification, with the stop location;
  - CPU overload (two FIFO 40 hogs) during the stop and the lane change: car stopped on the shoulder, 0 deadline
    misses, recording continuous (largest gap between 20 ms samples: 22 ms).
- **Kernel trace** of the stop under CPU overload: the hog used 99.3% of both vCPUs; vctl's ready-to-running latency
  p99 was 5.7 µs (max 7.2 µs, 407 wake-ups in 4 s) against its 20 ms period. Earlier runs on the same VM measured
  p99 up to 131 µs; VM scheduling varies from run to run.

Sixteen scenarios use a scripted AI (`bin/fake_ai`) so thresholds are repeatable; the four `cam_*` scenarios run
the real camera AI (camrx + dsm_ai) on recorded clips. The camera AI on QNX keeps up with the 30 fps demo video
(about 27 ms per frame for the whole pipeline, of which the landmark model is about 17 ms); with a live webcam,
`camsend.py` sends 15 fps by default.

## Stopping on the hard shoulder (EU, US, UK road profiles)

A car stopped in a live lane is a hazard of its own, so the Emergency Function does a minimal-risk manoeuvre
before it stops:

1. Hazards on, gentle braking (1.0 m/s²) for 1 s to warn following traffic.
2. A 5 s half-cosine lane change onto the hard shoulder (peak sideways acceleration 0.8-1.0 m/s² in the unit
   tests), still braking gently so the car keeps enough speed to steer with.
3. Then the normal stop on the shoulder at up to 3.0 m/s², brake hold, doors unlocked, eCall. The emergency
   record says where the car stopped (`"stop_location": "hard shoulder (EU, offset -3.0 m)"`).

`config/lifeline.conf` selects the road profile:

| `ef_region` | Lane | Hard shoulder | Side | Source |
|---|---|---|---|---|
| `eu` (default) | 3.50 m | 2.50 m | right | DESIGN, typical motorway values; national rules vary |
| `us` | 12 ft (3.66 m) | 10 ft (3.05 m) | right | FHWA Interstate design standard |
| `uk` | 3.65 m | 3.30 m | left | DESIGN, left-hand traffic |

`ef_shoulder = 0` stops in lane. Below `ef_shoulder_min_kmh` (50 km/h) the car is too slow to finish the lane change
and stops in lane. If vctl dies during the manoeuvre, fallback_brake reads vctl's last published target from shared
memory and finishes the move along the same path (`vctl_path` in `vctl/core/vctl_core.c`). In
`vctl_killed_during_ef`, vctl dies 1.0 m into the lane change and the car still stops at -3.00 m. Scenarios:
`sleep_to_ef` (EU), `shoulder_us`, `shoulder_too_slow_in_lane`, and every fault scenario checks where the car
stopped. The dashboard draws the region's lanes and shoulder and the planned path.

## Plug in your own driver-monitoring model

The supervisor does not care which AI it is talking to. Any process that sends `LF_DSM_RESULT` messages
(`struct lf_dsm_result` in `common/lf_msg.h`: face and eye confidences, eye openness, gaze zone, head yaw) to the
named server `lifeline/sup` can replace `dsm_ai`. Start it under SLM with the `dsm_ai` entry in
`system/slm-lifeline.xml` (its own user ID, SCHED_SPORADIC, no privileged abilities). The `cam_*` scenarios
replay recorded clips through the camera path and so exercise your model; the scripted scenarios
(`ai_killed_during_ef`, `ai_wrong_driver_ok`, ...) bypass inference and test how the rest of the system handles
missing or wrong results. `tools/probes/fake_ai.c` is a 137-line example of a result sender.

## Build and run

Full setup, step by step (QNX account, SDP install, creating the VM, firewall): [docs/SETUP.md](docs/SETUP.md).

### 1. Prerequisites (once)

1. A free QNX Everywhere licence and QNX SDP 8.0 installed on Windows 11 (default `%USERPROFILE%\qnx800`).
2. A QNX OS 8.0 x86_64 VM for VMware Workstation Pro: `mkqnximage --type=vmware --arch=x86_64 --build`
   (docs/SETUP.md, section 3). Start it and note its address (`ifconfig vmx0` on the VM).
3. CMake, Ninja, Python 3.11+ and OpenSSH on Windows; `pip install opencv-python numpy pygrabber` for the camera sender.
4. Clone into a path **without spaces** (qcc limitation on Windows), then point the tools at the VM:

```powershell
git clone https://github.com/nirvikpatel/lifeline-qnx.git C:\src\lifeline-qnx
cd C:\src\lifeline-qnx
copy tools\target.env.example tools\target.env   # set LF_TARGET to the VM address
```

### 2. Build, deploy and test

```powershell
. .\tools\env.ps1                         # SDP environment + VM address from tools\target.env
python tools\fetch_deps.py                # ncnn (built from source for QNX, ~40 min once) and Eigen, SHA-256 pinned
python tools\fetch_models.py              # face models, SHA-256 pinned (models/MODELS.md)
python tools\convert_models.py            # ONNX/TFLite -> ncnn, checked against the reference runtimes
cmake --preset qnx; cmake --build --preset qnx; cmake --install build/qnx
python tools\deploy.py --stop --run "sh system/start.sh"    # copy to /data/lifeline, start all 8 processes under SLM
python tools\test.py                      # expect: 10/10 test programs passed, 836 checks
python tools\scenario.py                  # expect: every scenario PASS (cam_* skipped without local recordings)
python tools\scenario.py --scripted-only  # the 16 scripted-AI scenarios only
python tools\scenario.py --list           # names and descriptions; run one with: python tools\scenario.py <name>
python tools\report.py                    # regenerate docs\EVIDENCE.md from evidence\
```

`start.sh` prints the process table (`pidin`) and the dashboard address. Stop everything with
`python tools\deploy.py --no-copy --run "sh system/stop.sh"`.

The four `cam_*` scenarios replay clips of a real face (`recordings/*.lfc`), which are not in the repository;
`scenario.py` skips them on a clean clone and says so. Record your own with `tools/record_clips.py`. Their committed
results are under `evidence/scenarios/cam_*`. The `ecall_ack` checks need the mock emergency centre running
(`python host\psap_mock.py`, step 3).

### 3. Run the live demo

Each in its own terminal on Windows, with Lifeline started on the VM (step 2):

```powershell
python host\psap_mock.py                  # MOCK emergency centre, view at http://localhost:9080
python host\camsend.py                    # webcam -> QNX (or: --video FILE to replay a recording)
python host\drive.py --assist             # keyboard: arrows, A = Assisted Mode, Space = I'm OK
start http://<VM IP>:8080/                # live dashboard, served from QNX
```

Look at the camera for the 30 s calibration, then close your eyes: microsleep at 1 s, sleep warning at 3 s,
"Are you OK?" at 6 s, and if you do not press Space, the emergency stop onto the hard shoulder and the eCall.
To inject faults during a stop, run on the VM: `slay -f dsm_ai`, `slay -f vctl`, or `bin/hog -p 40 -t 2 -d 12`.

### Configuration

All thresholds and settings are in `config/lifeline.conf`, each with its source (Euro NCAP, EU ADDW or DESIGN).
The file is range-checked at start; a process refuses to start on any error. Useful keys: `ef_region` (`eu`,
`us`, `uk`), `ef_shoulder` (0 = stop in lane), `ef_shoulder_min_kmh`, `psap_host` (the Windows address as seen
from the VM).

### Troubleshooting

- **ssh/scp fails with "Corrupted MAC on input":** keep the cipher options from `tools/target.env.example`.
- **No camera frames or eCall acknowledgement:** allow Python through Windows Firewall (docs/SETUP.md, section 6)
  and check `psap_host` in `config/lifeline.conf`.
- **Large timing jitter in the VM:** Windows power plan High performance and VMware process priority high
  (docs/SETUP.md, timing note).

## Repository layout

| Folder | Contents |
|---|---|
| `supervisor/`, `vctl/`, `fallback_brake/`, `vehsim/`, `ecall/` | the safety path (C), each with a pure-C `core/` that is unit-tested |
| `camrx/`, `dsm_ai/` | camera receiver and the face, eye and gaze AI (C++, ncnn) |
| `bridge/` | read-only dashboard server and web page |
| `common/` | IPC, shared memory, timers, config, logging, message definitions (`lf_msg.h`) |
| `system/` | SLM configuration, start and stop scripts |
| `config/` | `lifeline.conf` |
| `tests/` | unit tests that run on QNX |
| `tools/` | build, deploy, test, scenario runner, report; `tools/scenarios/*.json` defines each fault scenario |
| `host/` | Windows demo tools: camera sender, keyboard driver, mock emergency centre |
| `evidence/` | every recorded run on QNX |
| `docs/` | setup, architecture, evidence |

## Limitations

- Runs in a VM on a laptop; timing results describe this environment only.
- The vehicle, road, lead car and GNSS position are simulated. The manoeuvre assumes the hard shoulder is clear
  (no radar or camera check yet).
- The webcam and the frame sender run on Windows, outside QNX's control; a busy Windows host delays frames (G2).
- Scenario results use scripted AI outputs; camera-AI accuracy is evaluated on a small set of recorded clips only.
- Abilities are restricted with procnto abilities through SLM; the VM image is built without a secpol policy.
- No claim of ISO 26262, EN 15722 or any other compliance.

## License

Apache-2.0 ([LICENSE](LICENSE)). Third-party components keep their own licenses:

| Component | License | Use |
|---|---|---|
| [ncnn](https://github.com/Tencent/ncnn) 20261020 | BSD-3-Clause | inference on QNX (built from source) |
| [Eigen](https://eigen.tuxfamily.org) 3.4.0 | MPL-2.0 | head-pose fit |
| [stb_image](https://github.com/nothings/stb) 2.34 | MIT / public domain | JPEG decoding (`third_party/stb/`) |
| MediaPipe face landmarker, BlazeFace, canonical face model | Apache-2.0 (Google LLC) | models, not redistributed; see `models/MODELS.md` |
