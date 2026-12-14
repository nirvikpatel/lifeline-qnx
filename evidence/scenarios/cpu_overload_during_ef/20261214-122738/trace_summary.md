# Kernel trace summary: 20261214-122738

4.00 s of kernel events on 2 vCPUs (`tracelogger -s`, interrupt and kernel-call classes filtered out), decoded with `traceprinter`; summarised by tools/trace_summary.py.

## CPU time by process

| Process | CPU time | Share of all CPUs |
|---|---|---|
| hog | 7890.6 ms | 98.6% |
| proc_pool_thread | 60.8 ms | 0.8% |
| supervisor | 19.2 ms | 0.2% |
| vehsim | 10.3 ms | 0.1% |
| lfrec | 9.0 ms | 0.1% |
| vctl | 5.7 ms | 0.1% |
| fallback_brake | 2.8 ms | 0.0% |
| fsys_resmgr | 2.0 ms | 0.0% |
| tracelogger | 0.6 ms | 0.0% |

## Scheduling latency of the safety path (ready -> running)

| Process | Wake-ups | p50 | p99 | max |
|---|---|---|---|---|
| fallback_brake | 200 | 3.3 us | 15.5 us | 69.9 us |
| supervisor | 421 | 2.1 us | 19.2 us | 126.0 us |
| vctl | 407 | 2.5 us | 19.5 us | 62.5 us |
| vehsim | 400 | 3.5 us | 11.8 us | 54.2 us |
