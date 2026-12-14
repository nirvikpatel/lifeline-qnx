/*
 * Go/no-go G1: periodic timer lateness on the QNX VM.
 *
 * A CLOCK_MONOTONIC timer with an absolute start time and a fixed interval delivers a pulse every period.
 * The receiving thread runs at SCHED_FIFO <prio>. For release n, the scheduled time is start + n * period;
 * lateness = time the thread got the pulse - scheduled time. A miss is lateness >= period (deadline = period).
 *
 * Mode -r: instead of a periodic interval timer, re-arm a one-shot absolute timer for the next release on
 * every wake-up. On the VMware VM the interval timer runs about 0.06 % slow against CLOCK_MONOTONIC
 * (measured with clock_rate), so its phase drifts; absolute re-arming keeps every release tied to
 * CLOCK_MONOTONIC.
 *
 * Usage: timer_probe [-r] [-d seconds] [-p period_ms] [-P prio] [-o samples.csv]
 * Output: a human summary and one machine-readable line starting with "RESULT".
 */
#include <errno.h>
#include <inttypes.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/siginfo.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#define PULSE_CODE_TICK (_PULSE_CODE_MINAVAIL + 1)
#define MAX_SAMPLES 200000u

static int64_t g_late[MAX_SAMPLES];  /* allocated before the loop starts, no heap use */
static uint32_t g_rel[MAX_SAMPLES];  /* release index of each sample (gaps = skipped releases) */
static uint64_t g_mono[MAX_SAMPLES]; /* CLOCK_MONOTONIC wake-up time of each sample */

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static int cmp_i64(const void *a, const void *b)
{
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return (x > y) - (x < y);
}

static int64_t pct(const int64_t *sorted, size_t n, double p)
{
    size_t i = (size_t)(p * (double)(n - 1) + 0.5);
    return sorted[i < n ? i : n - 1];
}

int main(int argc, char **argv)
{
    long seconds = 600, period_ms = 20;
    int prio = 50, opt, rearm = 0;
    const char *csv = NULL;

    while ((opt = getopt(argc, argv, "rd:p:P:o:")) != -1) {
        switch (opt) {
        case 'r': rearm = 1; break;
        case 'd': seconds = strtol(optarg, NULL, 10); break;
        case 'p': period_ms = strtol(optarg, NULL, 10); break;
        case 'P': prio = (int)strtol(optarg, NULL, 10); break;
        case 'o': csv = optarg; break;
        default:
            fprintf(stderr, "usage: %s [-r] [-d seconds] [-p period_ms] [-P prio] [-o samples.csv]\n", argv[0]);
            return EXIT_FAILURE;
        }
    }
    if (seconds < 1 || period_ms < 1 || period_ms > 1000 || prio < 1 || prio > 254) {
        fprintf(stderr, "argument out of range\n");
        return EXIT_FAILURE;
    }
    uint64_t period_ns = (uint64_t)period_ms * 1000000ull;
    uint64_t total = (uint64_t)seconds * 1000ull / (uint64_t)period_ms;
    if (total > MAX_SAMPLES) {
        fprintf(stderr, "too many samples (%" PRIu64 " > %u)\n", total, MAX_SAMPLES);
        return EXIT_FAILURE;
    }

    struct sched_param sp = { .sched_priority = prio };
    int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    if (rc != 0) {
        fprintf(stderr, "pthread_setschedparam(FIFO %d): %s\n", prio, strerror(rc));
        return EXIT_FAILURE;
    }

    int chid = ChannelCreate(_NTO_CHF_PRIVATE);
    if (chid == -1) { perror("ChannelCreate"); return EXIT_FAILURE; }
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (coid == -1) { perror("ConnectAttach"); return EXIT_FAILURE; }

    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, prio, PULSE_CODE_TICK, 0);
    timer_t tid;
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) == -1) { perror("timer_create"); return EXIT_FAILURE; }

    /* First release 100 ms from now, aligned to a whole millisecond. */
    uint64_t start = (now_ns() / 1000000ull + 100ull) * 1000000ull;
    struct itimerspec its = {
        .it_value = { .tv_sec = (time_t)(start / 1000000000ull), .tv_nsec = (long)(start % 1000000000ull) },
        .it_interval = { .tv_sec = (time_t)(period_ns / 1000000000ull), .tv_nsec = (long)(period_ns % 1000000000ull) },
    };
    if (rearm) its.it_interval = (struct timespec){ 0, 0 };
    if (timer_settime(tid, TIMER_ABSTIME, &its, NULL) == -1) { perror("timer_settime"); return EXIT_FAILURE; }

    printf("timer_probe: period %ld ms, FIFO %d, %ld s (%" PRIu64 " releases), %s\n", period_ms, prio, seconds,
           total, rearm ? "absolute re-arm" : "interval timer");
    fflush(stdout);

    /*
     * Release k is due at start + k * period. On each wake-up, k is the newest release already due, and
     * lateness is measured against it. This is what a control loop sees: it always works on the newest period.
     * - If k advanced by more than one, the releases in between had no wake-up of their own: "skipped".
     * - If k did not advance, this pulse was queued for a release that was already handled late (pulses
     *   arrive in a burst after the VM was not scheduled): "burst", not a new sample.
     * A miss is a skipped release or a lateness >= period.
     */
    uint64_t n = 0, misses = 0, skipped = 0, bursts = 0, errors = 0, pulses = 0;
    uint64_t last_k = 0, last_t = 0, min_gap = UINT64_MAX, max_gap = 0;
    int have_k = 0;
    for (;;) {
        struct _pulse pulse;
        int r = MsgReceivePulse(chid, &pulse, sizeof pulse, NULL);
        uint64_t t = now_ns();
        if (r == -1) {
            if (errno == EINTR) continue;
            errors++;
            if (errors > 10) { perror("MsgReceivePulse"); return EXIT_FAILURE; }
            continue;
        }
        if (pulse.code != PULSE_CODE_TICK) continue;
        pulses++;
        if (t < start) continue; /* cannot happen with a correct absolute timer; ignore defensively */
        uint64_t k = (t - start) / period_ns;
        if (k >= total) break;
        if (have_k) {
            if (k == last_k) { bursts++; continue; }
            if (k > last_k + 1) { skipped += k - last_k - 1; misses += k - last_k - 1; }
            uint64_t gap = t - last_t;
            if (gap < min_gap) min_gap = gap;
            if (gap > max_gap) max_gap = gap;
        } else if (k > 0) {
            skipped += k;
            misses += k;
        }
        int64_t late = (int64_t)(t - (start + k * period_ns));
        g_rel[n] = (uint32_t)k;
        g_mono[n] = t;
        g_late[n++] = late;
        if (late >= (int64_t)period_ns) misses++;
        last_k = k;
        last_t = t;
        have_k = 1;
        if (rearm) {
            uint64_t next = start + (k + 1) * period_ns;
            its.it_value.tv_sec = (time_t)(next / 1000000000ull);
            its.it_value.tv_nsec = (long)(next % 1000000000ull);
            if (timer_settime(tid, TIMER_ABSTIME, &its, NULL) == -1) { perror("timer_settime"); return EXIT_FAILURE; }
        }
    }
    if (n == 0) { fprintf(stderr, "no samples\n"); return EXIT_FAILURE; }
    timer_delete(tid);

    if (csv) {
        FILE *f = fopen(csv, "w");
        if (!f) { perror(csv); }
        else {
            fprintf(f, "release,wake_mono_ns,lateness_ns\n");
            for (uint64_t i = 0; i < n; i++)
                fprintf(f, "%" PRIu32 ",%" PRIu64 ",%" PRId64 "\n", g_rel[i], g_mono[i], g_late[i]);
            fclose(f);
        }
    }

    qsort(g_late, (size_t)n, sizeof g_late[0], cmp_i64);
    double sum = 0;
    for (uint64_t i = 0; i < n; i++) sum += (double)g_late[i];
    struct utsname u;
    uname(&u);

    double p50 = pct(g_late, n, 0.50) / 1e3, p99 = pct(g_late, n, 0.99) / 1e3;
    double p999 = pct(g_late, n, 0.999) / 1e3, mx = g_late[n - 1] / 1e3, mn = g_late[0] / 1e3;
    printf("lateness us: min %.1f  mean %.1f  p50 %.1f  p99 %.1f  p99.9 %.1f  max %.1f\n",
           mn, sum / (double)n / 1e3, p50, p99, p999, mx);
    printf("pulse gap ms: min %.3f  max %.3f\n", min_gap / 1e6, max_gap / 1e6);
    printf("misses (lateness >= %ld ms or skipped): %" PRIu64 " (skipped %" PRIu64 ") of %" PRIu64
           " releases; queued burst pulses %" PRIu64 "\n", period_ms, misses, skipped, n + skipped, bursts);
    printf("RESULT mode=%s period_ms=%ld prio=%d samples=%" PRIu64 " p50_us=%.1f p99_us=%.1f p999_us=%.1f max_us=%.1f "
           "misses=%" PRIu64 " skipped=%" PRIu64 " bursts=%" PRIu64 " max_gap_us=%.1f os=\"%s %s %s\"\n",
           rearm ? "rearm" : "interval", period_ms, prio, n, p50, p99, p999, mx, misses, skipped, bursts, max_gap / 1e3,
           u.sysname, u.release, u.version);
    return EXIT_SUCCESS;
}
