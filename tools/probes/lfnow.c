/* Prints CLOCK_MONOTONIC in milliseconds: fault scripts stamp the moment of a fault in the same clock as the
 * Lifeline snapshots. Usage: lfnow [label]  ->  "FAULT <ms> <label>" */
#include <stdio.h>
#include <time.h>

int main(int argc, char **argv)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    printf("FAULT %lld %s\n", (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000, argc > 1 ? argv[1] : "");
    return 0;
}
