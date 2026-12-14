# Kernel trace summary: 20261207-190214

4.00 s of kernel events on 2 vCPUs (`tracelogger -s`, interrupt and kernel-call classes filtered out), decoded with `traceprinter`; summarised by tools/trace_summary.py.

## CPU time by process

| Process | CPU time | Share of all CPUs |
|---|---|---|
| proc_pool_thread | 7775.0 ms | 97.2% |
| resmgr chan 1 | 73.1 ms | 0.9% |
| fsys_resmgr | 26.0 ms | 0.3% |
| lfrec | 22.9 ms | 0.3% |
| vehsim | 19.9 ms | 0.2% |
| libgcc_s.so.1 | 15.1 ms | 0.2% |
| supervisor | 14.1 ms | 0.2% |
| sh | 11.9 ms | 0.1% |
| vctl | 9.1 ms | 0.1% |
| pipe | 6.4 ms | 0.1% |
| bridge | 6.4 ms | 0.1% |
| io-sock 188432 4 | 4.7 ms | 0.1% |

## Scheduling latency of the safety path (ready -> running)

| Process | Wake-ups | p50 | p99 | max |
|---|---|---|---|---|
| ecall | 13 | 2.4 us | 3.5 us | 3.5 us |
| fallback_brake | 209 | 31.3 us | 87.0 us | 127.8 us |
| supervisor | 411 | 17.6 us | 121.8 us | 622.5 us |
| vctl | 405 | 25.3 us | 131.1 us | 307.0 us |
| vehsim | 603 | 21.2 us | 46.8 us | 66.9 us |
