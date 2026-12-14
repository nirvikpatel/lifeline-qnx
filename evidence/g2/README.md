# G2: frame path, Windows webcam to camrx on QNX

Environment: Dell Latitude 3480 (i5-7200U, 2 cores / 4 threads), Windows 11 Home, VMware Workstation Pro,
QNX 8.0 VM with 2 vCPUs, NAT network. Windows power plan High performance, VMware priority high (see G1).
Webcam at 640x480, about 30 fps captured; camsend sends the newest frame at 15 fps.

Tools: `host/camsend.py` (Windows, OpenCV capture, JPEG quality 85; normal Windows priority in these runs,
see the correction below),
`tools/probes/camrx_probe.c` (QNX, validates `lf_frame_hdr`, answers echo messages, decodes JPEG with
stb_image), `tools/g2_run.py` (starts both, adds io-sock CPU time from `pidin times`, writes these files).
Rerun: `python tools/g2_run.py --format jpeg` and `--format rgb` (300 s each).

Pass condition: 15 fps at 640x480 for 5 minutes with no gap over 200 ms between frame arrivals on QNX.

## Results, 2026-12-02 (300 s each)

| | JPEG | RGB24 |
|---|---|---|
| Frames received, fps | 4501, 15.00 | 4501, 15.00 |
| Bandwidth | 0.87 MB/s (58 kB/frame) | 13.83 MB/s |
| Inter-arrival p50 / p99 / max | 66.4 / 132.7 / 266.4 ms | 66.0 / 113.7 / 185.1 ms |
| Gaps over 200 ms | 4 (**fail**) | 0 (pass) |
| Echo round trip p50 / p99 / max | 9.1 / 27.6 / 32.9 ms | 46.0 / 82.9 / 110.1 ms |
| camrx CPU (one vCPU) | 7.4% (includes JPEG decode, mean 5.5 ms, max 12.3 ms) | 2.6% |
| io-sock CPU (one vCPU) | 6.0% | 75.3% |
| Header or decode errors, sequence gaps | 0, 0 | 0, 0 |

io-sock uses about 0.3% when idle (`pidin times` over 15 s).

## Final JPEG run with the host idle (pass), 2026-12-02

Run by the user in a plain PowerShell window with Chrome closed and Kiro idle
(`python tools/g2_run.py --format jpeg --tag idle`, files `g2_jpeg_idle.txt` and `.csv`):

| | JPEG, host idle |
|---|---|
| Frames received, fps | 4501, 15.00 (0 header or decode errors, 0 sequence gaps) |
| Bandwidth | 0.77 MB/s (52 kB/frame) |
| Inter-arrival p50 / p99 / max | 66.6 / 84.9 / 162.2 ms |
| Gaps over 200 ms | **0 (pass)** |
| Echo round trip p50 / p99 / max | 6.9 / 9.0 / 12.6 ms |
| camrx CPU (one vCPU) | 5.1% (JPEG decode mean 3.8 ms, max 9.2 ms) |
| io-sock CPU (one vCPU) | 4.3% |

The slowest sends were still on Windows (wake-ups up to 110 ms late, one encode of 92 ms), so the demo must
run with the host otherwise idle: no heavy browser tabs, no builds.

## Where the JPEG gaps in the loaded runs come from

`camrx_probe` records the sender timestamp of every frame (`sender_ts_ns`, Windows `perf_counter`). For every
gap over 130 ms, the gap between send times is the same as the gap between arrival times (within a few ms),
so the delay happens on Windows before the frame is sent, not in the network or on QNX. camsend's slowest
frames show JPEG encodes of 100 to 260 ms (normally 5 to 12 ms) and late wake-ups of up to 117 ms.
During these runs Windows CPU use was 82 to 99% (Kiro IDE about 2.5 of 4 logical CPUs, Chrome about 0.5;
the VM about 2%). RGB24 needs almost no work on Windows, so it is less affected by host load, but it still
had sends of up to 215 ms after the due time.

Earlier runs, kept in the session notes only: JPEG runs had 2 to 3 gaps over 200 ms (max 312 to 338 ms);
a 60 s JPEG run had max 131 ms.

**Correction (found after these runs):** camsend's call to raise its Windows priority to High failed
silently (ctypes passed a truncated process handle), so **all G2 runs above, including the passing idle run,
ran at normal Windows priority**. The call is fixed (checked with GetPriorityClass = 0x80). The pass result
stands; High priority can only reduce the sender-side delays.

## Decision

Default format: **JPEG**. RGB24 makes io-sock take three quarters of one of the two vCPUs, which the AI
(about 60% of one vCPU) and the safety path cannot share. JPEG costs about 13% of one vCPU in total and has a
much shorter round trip. The JPEG gaps came from Windows host load; with the host idle JPEG passes (above).
