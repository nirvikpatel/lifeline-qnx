# Kernel trace summary: 20261214-154516

4.00 s of kernel events on 2 vCPUs (`tracelogger -s`, interrupt and kernel-call classes filtered out), decoded with `traceprinter`; summarised by tools/trace_summary.py.

## CPU time by process

| Process | CPU time | Share of all CPUs |
|---|---|---|
| hog | 7950.1 ms | 99.3% |
| proc_pool_thread | 18.1 ms | 0.2% |
| vehsim | 10.2 ms | 0.1% |
| lfrec | 8.6 ms | 0.1% |
| supervisor | 5.9 ms | 0.1% |
| vctl | 5.7 ms | 0.1% |
| fallback_brake | 2.5 ms | 0.0% |
| fsys_resmgr | 1.9 ms | 0.0% |
| tracelogger | 0.5 ms | 0.0% |

## Scheduling latency of the safety path (ready -> running)

| Process | Wake-ups | p50 | p99 | max |
|---|---|---|---|---|
| fallback_brake | 201 | 3.1 us | 6.0 us | 18.3 us |
| supervisor | 424 | 1.9 us | 32.8 us | 109.5 us |
| vctl | 407 | 2.4 us | 5.7 us | 7.2 us |
| vehsim | 400 | 3.9 us | 7.9 us | 15.4 us |
