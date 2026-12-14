#include "lf_time.h"

uint64_t lf_now_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return lf_ts_to_ns(&ts);
}

uint64_t lf_cpu_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) return 0;
    return lf_ts_to_ns(&ts);
}
