/* vctl: vehicle controller (Assisted Mode + Emergency Function), core in core/vctl_core.c.
 *
 * One thread, FIFO 50, channel "lifeline/vctl":
 *   20 ms re-armed absolute timer: read /lifeline_vehicle, vctl_step, devctl(DCMD_LF_ACTUATE) to vehsim,
 *   update heartbeat, lateness statistics and the lateness histogram in /lifeline_vctl (Requirement 7.7).
 *   LF_VCTL_REQUEST from the supervisor (lower priority): stored, replied with the current lf_vctl_status.
 * No heap after start, no file or network I/O in the loop; slog2 only on phase changes and errors.
 *
 * Usage: vctl [-c conf] [-P prio]
 */
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "core/vctl_core.h"
#include "lf_conf.h"
#include "lf_ipc.h"
#include "lf_log.h"
#include "lf_shm.h"
#include "lf_time.h"

#define REQUEST_STALE_NS (200 * LF_NS_PER_MS)

int main(int argc, char **argv)
{
    const char *conf_path = lf_conf_default_path();
    int prio = LF_PRIO_VCTL, opt;
    while ((opt = getopt(argc, argv, "c:P:")) != -1) {
        switch (opt) {
        case 'c': conf_path = optarg; break;
        case 'P': prio = atoi(optarg); break;
        default:
            fprintf(stderr, "usage: %s [-c conf] [-P prio]\n", argv[0]);
            return 2;
        }
    }
    lf_log_init("vctl", 0);
    static struct lf_conf conf;
    char err[256];
    if (lf_conf_load(conf_path, &conf, err, sizeof err) != 0) {
        LF_ERR("config: %s", err);
        return 1;
    }
    int rc = lf_set_fifo(prio);
    if (rc) LF_WARN("SCHED_FIFO %d: %s", prio, strerror(rc));

    void *p;
    if (lf_shm_create(LF_SHM_VCTL, sizeof(struct lf_shm_vctl), &p) != 0) {
        LF_ERR("shm %s: %s", LF_SHM_VCTL, strerror(errno));
        return 1;
    }
    struct lf_shm_vctl *shm = p;
    atomic_store(&shm->hist_total, 0);
    for (unsigned i = 0; i < LF_LAT_BINS; i++) atomic_store(&shm->hist[i], 0);

    struct lf_server srv;
    if (lf_server_attach(&srv, LF_NAME_VCTL) != 0) {
        LF_ERR("name_attach %s: %s", LF_NAME_VCTL, strerror(errno));
        return 1;
    }
    /* after name_attach: only the instance that owns the name publishes its identity */
    if (lf_proc_announce("vctl") != 0) LF_WARN("announce: %s", strerror(errno));
    struct vctl_core core;
    vctl_init(&core, &conf);
    const uint64_t period = lf_ms_to_ns((uint32_t)conf.control_period_ms);
    struct lf_period per;
    if (lf_period_init(&per, srv.self_coid, LF_PULSE_TIMER, prio, period, 0) != 0) {
        LF_ERR("timer: %s", strerror(errno));
        return 1;
    }

    struct lf_vctl_status st;
    memset(&st, 0, sizeof st);
    st.hdr.type = LF_VCTL_REQUEST;
    st.hdr.version = LF_MSG_VERSION;
    st.pid = getpid();
    st.ef_region = (uint16_t)conf.ef_region;
    st.chid = srv.att->chid;
    uint16_t req = LF_REQ_NONE, req_flags = 0, req_reason = 0, prev_phase = LF_PHASE_IDLE;
    uint64_t req_ns = 0;
    const void *vp = NULL;
    int veh_fd = -1;
    LF_INFO("vctl running at FIFO %d, period %d ms, pid %d", prio, conf.control_period_ms, st.pid);

    for (;;) {
        union {
            union lf_srv_any any;
            struct lf_vctl_request rq;
            uint8_t raw[128];
        } m;
        struct _msg_info info;
        size_t len = 0;
        long rcvid = lf_server_receive(&srv, &m, sizeof m, &info, &len);
        if (rcvid < 0) continue;
        if (rcvid > 0) {
            if (m.any.hdr.type == LF_VCTL_REQUEST && m.any.hdr.version == LF_MSG_VERSION && len >= sizeof m.rq &&
                m.rq.request <= LF_REQ_EF_CANCEL) {
                req = m.rq.request;
                req_flags = m.rq.flags;
                req_reason = m.rq.reason;
                req_ns = lf_now_ns();
                st.last_request_ns = req_ns;
                MsgReply(rcvid, 0, &st, sizeof st);
            } else {
                MsgError(rcvid, EINVAL);
            }
            continue;
        }
        if (m.any.pulse.code != LF_PULSE_TIMER) continue;

        /* ---- control period ---- */
        const uint64_t now = lf_now_ns();
        const uint64_t release = lf_period_tick(&per, now);
        const int64_t late = (int64_t)(now - release);

        if (!vp && lf_shm_open_ro(LF_SHM_VEHICLE, sizeof(struct lf_shm_vehicle), &vp) != 0) vp = NULL;
        struct lf_vehicle_state vs;
        int have_state = 0;
        if (vp) {
            const struct lf_shm_vehicle *v = vp;
            have_state = lf_seq_read(&v->lock, &vs, &v->st, sizeof vs, 8) == 0;
        }
        /* A supervisor that stopped talking cannot start anything new; an engaged EF stays latched. */
        const uint16_t eff_req = (req_ns && now - req_ns < REQUEST_STALE_NS) ? req : LF_REQ_NONE;
        const uint16_t eff_flags = (req_ns && now - req_ns < REQUEST_STALE_NS) ? req_flags : 0;
        struct lf_actuate_cmd cmd;
        if (have_state) {
            vctl_step(&core, &vs, eff_req, req_reason, eff_flags, &cmd);
            if (veh_fd == -1) veh_fd = open(LF_VEHICLE_PATH, O_RDWR);
            if (veh_fd != -1) {
                int r = devctl(veh_fd, DCMD_LF_ACTUATE, &cmd, sizeof cmd, NULL);
                if (r != EOK) {
                    if (st.actuate_errors++ < 10) LF_WARN("actuate rejected: %s", strerror(r));
                    if (r == EBADF || r == ENOENT || r == ESRCH) {
                        close(veh_fd);
                        veh_fd = -1;
                    }
                }
            }
            st.last_steer_cmd_rad = cmd.steer_angle_rad;
            st.last_accel_cmd_mps2 = cmd.accel_mps2;
        }
        st.ef_mrm = core.mrm;
        st.ef_y_ref_m = core.y_ref;
        st.ef_target_offset_m = core.mrm == VCTL_MRM_IN_LANE ? 0.0f : core.shoulder_offset_m;

        if (core.phase != prev_phase) {
            if (core.phase == LF_PHASE_EF_ACTIVE) st.ef_engaged_ns = now;
            if (core.phase == LF_PHASE_EF_STOPPED) st.ef_stopped_ns = now;
            LF_INFO("phase %u -> %u at %.1f km/h", prev_phase, core.phase, have_state ? vs.speed_mps * 3.6 : 0.0);
            prev_phase = core.phase;
        }
        st.phase = core.phase;
        st.ef_reason = core.ef_reason;
        st.heartbeat++;
        st.last_release_ns = release;
        st.cycles = per.releases;
        st.deadline_misses = per.misses;
        st.last_lateness_ns = late;
        st.max_lateness_ns = per.max_lateness_ns;

        lf_seq_write_begin(&shm->lock);
        shm->st = st;
        lf_seq_write_end(&shm->lock);
        uint64_t bin = late > 0 ? (uint64_t)late / LF_LAT_BIN_NS : 0;
        if (bin >= LF_LAT_BINS) bin = LF_LAT_BINS - 1;
        atomic_fetch_add(&shm->hist[bin], 1);
        atomic_store(&shm->recent_us[per.releases % LF_LAT_RECENT], (uint32_t)(late > 0 ? late / 1000 : 0));
        atomic_fetch_add(&shm->hist_total, 1);
    }
}
