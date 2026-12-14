/* Monotonic time helpers. All Lifeline timestamps are CLOCK_MONOTONIC nanoseconds in uint64_t. */
#ifndef LF_TIME_H
#define LF_TIME_H

#include <stdint.h>
#include <time.h>


#ifdef __cplusplus
extern "C" {
#endif
#define LF_NS_PER_MS 1000000ull
#define LF_NS_PER_S 1000000000ull

static inline uint64_t lf_ms_to_ns(uint32_t ms) { return (uint64_t)ms * LF_NS_PER_MS; }

/* Saturates at UINT32_MAX ms (about 49 days). */
static inline uint32_t lf_ns_to_ms(uint64_t ns)
{
    uint64_t ms = ns / LF_NS_PER_MS;
    return ms > UINT32_MAX ? UINT32_MAX : (uint32_t)ms;
}

static inline uint64_t lf_ts_to_ns(const struct timespec *ts)
{
    return (uint64_t)ts->tv_sec * LF_NS_PER_S + (uint64_t)ts->tv_nsec;
}

static inline struct timespec lf_ns_to_ts(uint64_t ns)
{
    struct timespec ts;
    ts.tv_sec = (time_t)(ns / LF_NS_PER_S);
    ts.tv_nsec = (long)(ns % LF_NS_PER_S);
    return ts;
}

/* a - b, or 0 if b is later (timestamps from different sources may be slightly out of order). */
static inline uint64_t lf_elapsed_ns(uint64_t a, uint64_t b) { return a > b ? a - b : 0; }

/* CLOCK_MONOTONIC now. Returns 0 only if clock_gettime fails (not expected for CLOCK_MONOTONIC). */
uint64_t lf_now_ns(void);

/* Process CPU time used so far (CLOCK_PROCESS_CPUTIME_ID). */
uint64_t lf_cpu_ns(void);

#ifdef __cplusplus
}
#endif

#endif
