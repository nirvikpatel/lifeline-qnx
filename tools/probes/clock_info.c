/* Diagnostic: print the kernel clock period and the real interval of a 20 ms periodic timer. */
#include <stdint.h>
#include <stdio.h>
#include <sys/neutrino.h>
#include <time.h>

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

int main(void)
{
    struct _clockperiod cp;
    if (ClockPeriod(CLOCK_MONOTONIC, NULL, &cp, 0) == -1) { perror("ClockPeriod"); return 1; }
    printf("ClockPeriod: %lu ns (fract %ld)\n", (unsigned long)cp.nsec, (long)cp.fract);
    struct timespec res;
    clock_getres(CLOCK_MONOTONIC, &res);
    printf("clock_getres: %ld ns\n", res.tv_nsec);

    int chid = ChannelCreate(_NTO_CHF_PRIVATE);
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, 10, _PULSE_CODE_MINAVAIL, 0);
    timer_t tid;
    timer_create(CLOCK_MONOTONIC, &ev, &tid);
    struct itimerspec its = { .it_value = { 0, 20000000 }, .it_interval = { 0, 20000000 } };
    timer_settime(tid, 0, &its, NULL);
    struct itimerspec got;
    timer_gettime(tid, &got);
    printf("timer_gettime interval: %ld ns\n", got.it_interval.tv_nsec);

    struct _pulse p;
    MsgReceivePulse(chid, &p, sizeof p, NULL);
    uint64_t t0 = now_ns();
    for (int i = 0; i < 100; i++) MsgReceivePulse(chid, &p, sizeof p, NULL);
    printf("measured interval over 100 pulses: %.3f ms\n", (double)(now_ns() - t0) / 100.0 / 1e6);
    return 0;
}
