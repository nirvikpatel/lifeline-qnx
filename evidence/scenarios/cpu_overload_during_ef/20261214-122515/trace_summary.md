# Kernel trace summary: 20261214-122515

4.00 s of kernel events on 2 vCPUs (`tracelogger -s`, interrupt and kernel-call classes filtered out), decoded with `traceprinter`; summarised by tools/trace_summary.py.

## CPU time by process

| Process | CPU time | Share of all CPUs |
|---|---|---|
| proc_pool_thread | 7891.4 ms | 98.6% |
| resmgr chan 1 | 40.8 ms | 0.5% |
| vehsim | 16.4 ms | 0.2% |
| supervisor | 13.3 ms | 0.2% |
| lfrec | 13.3 ms | 0.2% |
| fsys_resmgr | 7.0 ms | 0.1% |
| vctl | 6.4 ms | 0.1% |
| lfinput | 3.8 ms | 0.0% |
| io-sock 188432 3 | 3.2 ms | 0.0% |
| fallback_brake | 2.8 ms | 0.0% |
| tracelogger | 2.0 ms | 0.0% |
| bridge | 1.0 ms | 0.0% |

## Scheduling latency of the safety path (ready -> running)

| Process | Wake-ups | p50 | p99 | max |
|---|---|---|---|---|
| fallback_brake | 200 | 29.6 us | 65.3 us | 80.1 us |
| supervisor | 420 | 20.0 us | 62.5 us | 126.2 us |
| vctl | 400 | 21.2 us | 58.5 us | 68.1 us |
| vehsim | 603 | 21.4 us | 39.6 us | 53.0 us |
