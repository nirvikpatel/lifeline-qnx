/* fallback_brake: last-resort stop if vctl dies or hangs during the Emergency Function (Requirement 8).
 *
 * FIFO 55 (above vctl), 20 ms timer offset by half a period from vctl's releases. Reads only /lifeline_vctl
 * and /lifeline_vehicle; no dependency on dsm_ai, camrx, bridge or the network (8.3).
 *
 * vctl is lost when
 *  - the kernel reports its death: fallback_brake attaches a connection to vctl's channel (ConnectAttach with
 *    the pid and chid vctl publishes; this sends no message, so it cannot block on a hung vctl). Its own channel
 *    has _NTO_CHF_COID_DISCONNECT, so the kernel delivers _PULSE_CODE_COIDDEATH when vctl's process ends
 *    (even before a parent reaps it); or
 *  - its heartbeat has not advanced for fallback_heartbeat_periods periods (hang or starvation).
 * If the EF was active, fallback_brake takes over: it finishes vctl's lateral plan (the lane centre, or the
 * hard shoulder if vctl was moving there; target from vctl's last published status) along the same half-cosine
 * path, brakes at 2.5 m/s^2, hazards on, brake hold and doors unlocked at standstill. Outside the EF it does nothing; SLM restarts vctl (8.2).
 *
 * Usage: fallback_brake [-c conf] [-P prio]
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../vctl/core/vctl_core.h"
#include "lf_conf.h"
#include "lf_ipc.h"
#include "lf_log.h"
#include "lf_shm.h"
#include "lf_time.h"

int main(int argc, char **argv)
{
    const char *conf_path = lf_conf_default_path();
    int prio = LF_PRIO_FALLBACK, opt;
    while ((opt = getopt(argc, argv, "c:P:")) != -1) {
        switch (opt) {
        case 'c': conf_path = optarg; break;
        case 'P': prio = atoi(optarg); break;
        default:
            fprintf(stderr, "usage: %s [-c conf] [-P prio]\n", argv[0]);
            return 2;
        }
    }
    lf_log_init("fallback_brake", 0);
    static struct lf_conf conf;
    char err[256];
    if (lf_conf_load(conf_path, &conf, err, sizeof err) != 0) {
        LF_ERR("config: %s", err);
        return 1;
    }
    int rc = lf_set_fifo(prio);
    if (rc) LF_WARN("SCHED_FIFO %d: %s", prio, strerror(rc));
    if (lf_proc_announce("fallback_brake") != 0) LF_WARN("announce: %s", strerror(errno));

    const int chid = ChannelCreate(_NTO_CHF_PRIVATE | _NTO_CHF_COID_DISCONNECT);
    const int self = chid == -1 ? -1 : ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (self == -1) {
        LF_ERR("channel: %s", strerror(errno));
        return 1;
    }
    const uint64_t period = lf_ms_to_ns((uint32_t)conf.control_period_ms);
    const float decel = (float)conf.fallback_decel_mps2_x10 / 10.0f;
    const uint64_t hb_limit = (uint64_t)conf.fallback_heartbeat_periods;

    /* Align to vctl: first release half a period after a vctl release if vctl is already running. */
    const void *cp = NULL, *vp = NULL;
    uint64_t start = 0;
    if (lf_shm_open_ro(LF_SHM_VCTL, sizeof(struct lf_shm_vctl), &cp) == 0) {
        const struct lf_shm_vctl *c = cp;
        struct lf_vctl_status s;
        if (lf_seq_read(&c->lock, &s, &c->st, sizeof s, 8) == 0 && s.last_release_ns) {
            const uint64_t now = lf_now_ns();
            start = s.last_release_ns + period / 2;
            while (start <= now) start += period;
        }
    }
    struct lf_period per;
    if (lf_period_init(&per, self, LF_PULSE_TIMER, prio, period, start) != 0) {
        LF_ERR("timer: %s", strerror(errno));
        return 1;
    }

    struct lf_vctl_status last;
    memset(&last, 0, sizeof last);
    uint64_t last_hb = 0, stale_periods = 0;
    int ef_active = 0, took_over = 0, dead = 0, fd = -1, vctl_coid = -1;
    /* Restarted while vehsim has fallback latched (a takeover was in progress): resume it at once. */
    if (lf_shm_open_ro(LF_SHM_VEHICLE, sizeof(struct lf_shm_vehicle), &vp) == 0) {
        const struct lf_shm_vehicle *v = vp;
        struct lf_vehicle_state vs;
        if (lf_seq_read(&v->lock, &vs, &v->st, sizeof vs, 8) == 0 && vs.cmd_source == LF_SRC_FALLBACK) {
            took_over = 1;
            last.last_steer_cmd_rad = vs.steer_angle_rad;
            if (cp) { /* lateral target from vctl's last published status */
                const struct lf_shm_vctl *c = cp;
                struct lf_vctl_status s;
                if (lf_seq_read(&c->lock, &s, &c->st, sizeof s, 8) == 0) last.ef_target_offset_m = s.ef_target_offset_m;
            }
            LF_WARN("restarted during a fallback stop: resuming the takeover");
        }
    } else {
        vp = NULL;
    }
    pid_t watched_pid = 0;
    uint32_t seq = 0;
    LF_INFO("fallback_brake armed at FIFO %d: takeover on vctl death or %llu missed heartbeats during the EF", prio,
            (unsigned long long)hb_limit);

    for (;;) {
        struct _pulse pl;
        if (MsgReceive(chid, &pl, sizeof pl, NULL) != 0) continue;
        if (pl.code == _PULSE_CODE_COIDDEATH) {
            if (pl.value.sival_int == vctl_coid) {
                dead = 1; /* acted on at this period's check below */
                ConnectDetach(vctl_coid);
                vctl_coid = -1;
            }
            if (!took_over) goto check;
            continue;
        }
        if (pl.code != LF_PULSE_TIMER) continue;
        lf_period_tick(&per, lf_now_ns());
    check:;
        const uint64_t now = lf_now_ns();
        if (!cp && lf_shm_open_ro(LF_SHM_VCTL, sizeof(struct lf_shm_vctl), &cp) != 0) cp = NULL;
        if (!vp && lf_shm_open_ro(LF_SHM_VEHICLE, sizeof(struct lf_shm_vehicle), &vp) != 0) vp = NULL;

        if (!took_over && cp) {
            const struct lf_shm_vctl *c = cp;
            struct lf_vctl_status s;
            if (lf_seq_read(&c->lock, &s, &c->st, sizeof s, 8) == 0) {
                if (s.heartbeat != last_hb) {
                    last_hb = s.heartbeat;
                    stale_periods = 0;
                    last = s;
                    ef_active = s.phase == LF_PHASE_EF_ACTIVE || s.phase == LF_PHASE_EF_STOPPED;
                    if (s.pid > 0 && s.pid != watched_pid) { /* new (or restarted) vctl: watch it */
                        if (vctl_coid != -1) ConnectDetach(vctl_coid);
                        vctl_coid = ConnectAttach(0, s.pid, s.chid, _NTO_SIDE_CHANNEL, 0);
                        watched_pid = s.pid;
                        dead = 0;
                        if (vctl_coid == -1) LF_WARN("cannot attach to vctl: %s (heartbeat only)", strerror(errno));
                    }
                } else if (last_hb && pl.code == LF_PULSE_TIMER) {
                    stale_periods++;
                }
            }
            const int hung = last_hb && stale_periods >= hb_limit;
            if ((dead || hung) && ef_active) {
                took_over = 1;
                LF_WARN("vctl %s during the EF: taking over %.1f ms after its last heartbeat",
                        dead ? "died (kernel notification)" : "missed heartbeats",
                        (double)(now - last.last_release_ns) / 1e6);
            } else if (dead || (hung && stale_periods == hb_limit)) {
                LF_WARN("vctl %s outside the EF: not intervening (SLM restarts it)", dead ? "died" : "hung");
                dead = 0;
            }
        }
        if (!took_over) continue;

        /* ---- takeover: finish the lateral plan and stop ---- */
        struct lf_vehicle_state vs;
        memset(&vs, 0, sizeof vs);
        if (vp) {
            const struct lf_shm_vehicle *v = vp;
            lf_seq_read(&v->lock, &vs, &v->st, sizeof vs, 8);
        }
        const int standstill = vs.speed_mps < 0.1f;
        /* Lateral: from where the car is to vctl's target (lane centre or shoulder), half-cosine path. */
        static int lat_init;
        static float lat_y0, lat_t, lat_T, steer;
        const float dt = (float)conf.control_period_ms / 1000.0f;
        if (!lat_init && vp) {
            lat_init = 1;
            lat_y0 = vs.lane_offset_m;
            const float d = last.ef_target_offset_m - lat_y0;
            lat_T = d < 0 ? -d * 1.6f : d * 1.6f;
            if (lat_T < 1.5f) lat_T = 1.5f;
            if (lat_T > VCTL_MRM_LC_S) lat_T = VCTL_MRM_LC_S;
            steer = vs.steer_angle_rad;
            LF_INFO("takeover lateral plan: %.2f m -> %.2f m over %.1f s", (double)lat_y0,
                    (double)last.ef_target_offset_m, (double)lat_T);
        }
        float y_ref = last.ef_target_offset_m, y_rate = 0.0f;
        if (lat_init) vctl_path(lat_y0, last.ef_target_offset_m, lat_t, lat_T, &y_ref, &y_rate);
        lat_t += dt;
        const float want = vs.speed_mps > 0.5f ? vctl_lateral_to(&vs, y_ref, y_rate) : steer;
        const float step = 0.30f * dt; /* same steering rate limit as vctl */
        steer += want - steer > step ? step : (want - steer < -step ? -step : want - steer);
        struct lf_actuate_cmd cmd;
        memset(&cmd, 0, sizeof cmd);
        cmd.source = LF_SRC_FALLBACK;
        cmd.seq = ++seq;
        cmd.steer_angle_rad = steer; /* Requirement 8.1, extended: track the lateral plan, not a frozen angle */
        cmd.accel_mps2 = -decel;
        cmd.flags = LF_ACT_TAKEOVER | LF_ACT_HAZARDS | (standstill ? (LF_ACT_BRAKE_HOLD | LF_ACT_DOORS_UNLOCK) : 0);
        if (fd == -1) fd = open(LF_VEHICLE_PATH, O_RDWR);
        if (fd != -1) {
            int r = devctl(fd, DCMD_LF_ACTUATE, &cmd, sizeof cmd, NULL);
            if (r != EOK && seq < 10) LF_ERR("actuate rejected: %s", strerror(r));
        }
        static int stop_logged;
        if (standstill && !stop_logged) {
            stop_logged = 1;
            LF_INFO("fallback stop complete: standstill, brake hold, hazards on");
        }
    }
}
