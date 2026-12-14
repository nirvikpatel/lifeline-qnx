/*
 * Diagnostic for G1: compare the rate of three time sources over N seconds of 20 ms timer pulses:
 *   timer pulses * period, CLOCK_MONOTONIC, and raw ClockCycles() / cycles_per_sec from the syspage.
 * The host wraps the call with its own clock to compare against real time.
 */
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>
#include <time.h>

static uint64_t mono_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

int main(int argc, char **argv)
{
    int seconds = argc > 1 ? atoi(argv[1]) : 60;
    if (seconds < 1 || seconds > 3600) return 1;
    uint64_t cps = SYSPAGE_ENTRY(qtime)->cycles_per_sec;

    int chid = ChannelCreate(_NTO_CHF_PRIVATE);
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, 50, _PULSE_CODE_MINAVAIL, 0);
    timer_t tid;
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) == -1) { perror("timer_create"); return 1; }
    struct itimerspec its = { .it_value = { 0, 20000000 }, .it_interval = { 0, 20000000 } };
    timer_settime(tid, 0, &its, NULL);

    struct _pulse p;
    MsgReceivePulse(chid, &p, sizeof p, NULL);
    uint64_t m0 = mono_ns(), c0 = ClockCycles();
    int n = seconds * 50;
    for (int i = 0; i < n; i++) MsgReceivePulse(chid, &p, sizeof p, NULL);
    uint64_t m1 = mono_ns(), c1 = ClockCycles();

    double t_timer = n * 0.020, t_mono = (m1 - m0) / 1e9, t_cyc = (double)(c1 - c0) / (double)cps;
    printf("cycles_per_sec=%" PRIu64 "\n", cps);
    printf("timer=%.4f s  monotonic=%.4f s  clockcycles=%.4f s\n", t_timer, t_mono, t_cyc);
    printf("monotonic/timer=%.5f  cycles/timer=%.5f\n", t_mono / t_timer, t_cyc / t_timer);
    return 0;
}
