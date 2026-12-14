/* lfhist: prints vctl's release-lateness histogram and counters from /lifeline_vctl (read-only) as one line:
 *   HIST cycles misses max_ns total b0 b1 ... b200      (0.1 ms bins, last bin = 20 ms or more)
 * tools/timing_run.py takes one reading before and one after a run and reports the difference. */
#include <stdatomic.h>
#include <stdio.h>

#include "lf_shm.h"

int main(void)
{
    const void *p;
    if (lf_shm_open_ro(LF_SHM_VCTL, sizeof(struct lf_shm_vctl), &p) != 0) {
        perror("lfhist: " LF_SHM_VCTL);
        return 1;
    }
    struct lf_shm_vctl *c = (struct lf_shm_vctl *)p;
    struct lf_vctl_status s;
    if (lf_seq_read(&c->lock, &s, &c->st, sizeof s, 100) != 0) return 1;
    printf("HIST %llu %llu %lld %llu", (unsigned long long)s.cycles, (unsigned long long)s.deadline_misses,
           (long long)s.max_lateness_ns, (unsigned long long)atomic_load(&c->hist_total));
    for (unsigned i = 0; i < LF_LAT_BINS; i++) printf(" %u", atomic_load(&c->hist[i]));
    printf("\n");
    return 0;
}
