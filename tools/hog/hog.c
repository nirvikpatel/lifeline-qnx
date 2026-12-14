/* CPU hog for fault injection (Task 12.1, Requirement 9.2): busy threads at a chosen SCHED_FIFO priority.
 * With 2 vCPUs, one thread per vCPU (-t 2) is needed to load the whole machine.
 * Usage: hog [-p prio] [-t threads] [-d seconds]      defaults: prio 40 (below the supervisor), 2 threads, 60 s
 */
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int g_prio = 40;
static double g_seconds = 60;

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void *spin(void *arg)
{
    (void)arg;
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = g_prio;
    int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    if (rc) fprintf(stderr, "hog: SCHED_FIFO %d: %s\n", g_prio, strerror(rc));
    const double end = now_s() + g_seconds;
    volatile unsigned long x = 0;
    while (now_s() < end) x = x + 1;
    return NULL;
}

int main(int argc, char **argv)
{
    int threads = 2, opt;
    while ((opt = getopt(argc, argv, "p:t:d:")) != -1) {
        switch (opt) {
        case 'p': g_prio = atoi(optarg); break;
        case 't': threads = atoi(optarg); break;
        case 'd': g_seconds = atof(optarg); break;
        default:
            fprintf(stderr, "usage: %s [-p prio] [-t threads] [-d seconds]\n", argv[0]);
            return 2;
        }
    }
    if (threads < 1 || threads > 16 || g_prio < 1 || g_prio > 63) {
        fprintf(stderr, "hog: threads 1..16, prio 1..63\n");
        return 2;
    }
    printf("hog: %d thread(s) at FIFO %d for %.0f s\n", threads, g_prio, g_seconds);
    fflush(stdout);
    pthread_t t[16];
    for (int i = 0; i < threads; i++) pthread_create(&t[i], NULL, spin, NULL);
    for (int i = 0; i < threads; i++) pthread_join(t[i], NULL);
    return 0;
}
