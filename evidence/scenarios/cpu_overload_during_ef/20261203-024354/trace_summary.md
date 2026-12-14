# Kernel trace summary: 20261203-024354

4.00 s of kernel events on 2 vCPUs (`tracelogger -s`, interrupt and kernel-call classes filtered out), decoded with `traceprinter`; summarised by tools/trace_summary.py.

## CPU time by process

| Process | CPU time | Share of all CPUs |
|---|---|---|
| hog | 7967.5 ms | 99.5% |
| proc_pool_thread | 15.7 ms | 0.2% |
| vehsim | 8.6 ms | 0.1% |
| vctl | 4.6 ms | 0.1% |
| supervisor | 3.9 ms | 0.0% |
| fallback_brake | 2.2 ms | 0.0% |
| fsys_resmgr | 0.8 ms | 0.0% |
| tracelogger | 0.4 ms | 0.0% |

## Scheduling latency of the safety path (ready -> running)

| Process | Wake-ups | p50 | p99 | max |
|---|---|---|---|---|
| fallback_brake | 200 | 3.0 us | 5.0 us | 5.3 us |
| supervisor | 421 | 1.7 us | 4.3 us | 27.0 us |
| vctl | 407 | 2.0 us | 4.9 us | 17.0 us |
| vehsim | 400 | 2.8 us | 4.4 us | 5.6 us |
