# Kernel trace summary: 20261214-124011

4.00 s of kernel events on 2 vCPUs (`tracelogger -s`, interrupt and kernel-call classes filtered out), decoded with `traceprinter`; summarised by tools/trace_summary.py.

## CPU time by process

| Process | CPU time | Share of all CPUs |
|---|---|---|
| proc_pool_thread | 7858.5 ms | 98.2% |
| resmgr chan 1 | 76.5 ms | 1.0% |
| vehsim | 19.2 ms | 0.2% |
| lfrec | 8.5 ms | 0.1% |
| supervisor | 8.3 ms | 0.1% |
| vctl | 7.3 ms | 0.1% |
| fsys_resmgr | 7.0 ms | 0.1% |
| lfinput | 6.9 ms | 0.1% |
| fallback_brake | 2.8 ms | 0.0% |
| io-sock 188432 3 | 2.6 ms | 0.0% |
| tracelogger | 2.3 ms | 0.0% |
| bridge | 1.1 ms | 0.0% |

## Scheduling latency of the safety path (ready -> running)

| Process | Wake-ups | p50 | p99 | max |
|---|---|---|---|---|
| fallback_brake | 201 | 22.8 us | 51.3 us | 69.4 us |
| supervisor | 410 | 25.3 us | 66.6 us | 113.2 us |
| vctl | 400 | 8.7 us | 36.9 us | 41.9 us |
| vehsim | 1295 | 0.6 us | 43.0 us | 75.7 us |
