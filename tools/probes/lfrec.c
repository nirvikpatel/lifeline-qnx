/* lfrec: scenario recorder. Every 20 ms it reads the supervisor snapshot (LF_STATE_GET), the vehicle state and
 * the vctl status (read-only shared memory) and writes one CSV row; supervisor events are written once each.
 * Runs at FIFO 9 by default (below everything it observes). Times are CLOCK_MONOTONIC ms.
 *
 * Usage: lfrec -o prefix [-d seconds] [-p fifo_prio]      writes <prefix>_timing.csv and <prefix>_events.csv
 */
#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../../supervisor/core/sup_core.h"
#include "lf_ipc.h"
#include "lf_shm.h"
#include "lf_time.h"

int main(int argc, char **argv)
{
    const char *prefix = "/tmp/lfrec";
    double dur = 60;
    int opt, prio = 9;
    while ((opt = getopt(argc, argv, "o:d:p:")) != -1) {
        if (opt == 'o') prefix = optarg;
        else if (opt == 'd') dur = atof(optarg);
        else if (opt == 'p') prio = atoi(optarg);
        else {
            fprintf(stderr, "usage: %s -o prefix [-d seconds] [-p fifo_prio]\n", argv[0]);
            return 2;
        }
    }
    /* Default FIFO 9, below everything it observes. Overload scenarios pass -p 41 (above the FIFO 40 hog, below
     * the safety path at 45-60) so the recording has no gap while the CPU is saturated. */
    lf_set_fifo(prio);
    char path[256];
    snprintf(path, sizeof path, "%s_timing.csv", prefix);
    FILE *ft = fopen(path, "w");
    snprintf(path, sizeof path, "%s_events.csv", prefix);
    FILE *fe = fopen(path, "w");
    if (!ft || !fe) {
        fprintf(stderr, "lfrec: cannot write %s: %s\n", path, strerror(errno));
        return 1;
    }
    fprintf(ft, "t_ms,sup_ok,state,avail,warn,telltales,off_road_ms,eyes_closed_ms,phase_ms,results,speed_kmh,"
                "lane_offset_m,lead_gap_m,source,hazards,brake_hold,doors,accel,vctl_ok,vctl_phase,vctl_misses,"
                "vctl_cycles,vctl_last_late_us,vctl_hb_age_ms\n");
    fprintf(fe, "t_ms,event,detail,value\n");

    int sup = -1;
    const void *vp = NULL, *cp = NULL;
    static struct lf_sup_snapshot s;
    uint64_t last_ev_t = 0;
    const uint64_t t0 = lf_now_ns(), period = 20 * LF_NS_PER_MS;
    for (uint64_t next = t0; next < t0 + (uint64_t)(dur * 1e9); next += period) {
        struct timespec ts = lf_ns_to_ts(next);
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL);
        const uint64_t now = lf_now_ns();
        if (sup == -1) sup = name_open(LF_NAME_SUP, 0);
        if (!vp && lf_shm_open_ro(LF_SHM_VEHICLE, sizeof(struct lf_shm_vehicle), &vp) != 0) vp = NULL;
        if (!cp && lf_shm_open_ro(LF_SHM_VCTL, sizeof(struct lf_shm_vctl), &cp) != 0) cp = NULL;
        int sok = 0;
        if (sup != -1) {
            struct lf_msg_hdr q = { LF_STATE_GET, LF_MSG_VERSION };
            struct sigevent ub;
            SIGEV_UNBLOCK_INIT(&ub);
            uint64_t to = 15 * LF_NS_PER_MS;
            TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, &ub, &to, NULL);
            sok = MsgSend(sup, &q, sizeof q, &s, sizeof s) != -1;
            if (!sok) {
                name_close(sup);
                sup = -1;
            }
        }
        struct lf_vehicle_state v;
        memset(&v, 0, sizeof v);
        if (vp) lf_seq_read(&((const struct lf_shm_vehicle *)vp)->lock, &v, &((const struct lf_shm_vehicle *)vp)->st, sizeof v, 8);
        struct lf_vctl_status c;
        memset(&c, 0, sizeof c);
        int cok = cp && lf_seq_read(&((const struct lf_shm_vctl *)cp)->lock, &c, &((const struct lf_shm_vctl *)cp)->st,
                                    sizeof c, 8) == 0 && c.last_release_ns;
        fprintf(ft, "%llu,%d,%s,%u,%u,%u,%u,%u,%u,%u,%.2f,%.3f,%.2f,%u,%u,%u,%u,%.2f,%d,%u,%llu,%llu,%lld,%.1f\n",
                (unsigned long long)(now / LF_NS_PER_MS), sok, sok ? sup_state_name(s.state) : "-",
                sok ? s.availability : 9u, sok ? s.warning_level : 0u, sok ? s.telltales : 0u, sok ? s.off_road_ms : 0u,
                sok ? s.eyes_closed_ms : 0u, sok ? s.phase_elapsed_ms : 0u, sok ? s.results_received : 0u,
                v.speed_mps * 3.6, v.lane_offset_m, v.lead_present ? v.lead_dist_m : -1.0f, v.cmd_source,
                (v.lamps & LF_LAMP_HAZARDS) ? 1u : 0u, v.brake_hold, v.doors_unlocked, v.accel_mps2, cok,
                c.phase, (unsigned long long)c.deadline_misses, (unsigned long long)c.cycles,
                (long long)(c.last_lateness_ns / 1000),
                cok && now > c.last_release_ns ? (double)(now - c.last_release_ns) / 1e6 : -1.0);
        if (sok)
            for (uint32_t i = 0; i < s.event_count; i++) {
                const struct lf_event *e = &s.events[i];
                if (e->t_ns <= last_ev_t) continue;
                last_ev_t = e->t_ns;
                fprintf(fe, "%llu,%s,%s,%u\n", (unsigned long long)(e->t_ns / LF_NS_PER_MS), sup_event_name(e->type),
                        e->type == LF_EV_STATE ? sup_state_name(e->detail) : "", e->value);
            }
    }
    fclose(ft);
    fclose(fe);
    return 0;
}
