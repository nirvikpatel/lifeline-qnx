/* supervisor: turns AI results into driver states with deterministic timers (core in core/sup_core.c).
 *
 * Main thread, FIFO 45, channel "lifeline/sup":
 *   LF_DSM_RESULT  from dsm_ai (lower priority)  -> sup_on_result, reply lf_ack
 *   LF_STATE_GET   from ecall, bridge            -> reply lf_sup_snapshot
 *   LF_SUBSCRIBE   from ecall                    -> registered event, delivered on standstill (LF_PULSE_STOPPED)
 *   20 ms timer pulse: read /lifeline_vehicle, sup_tick, LF_VCTL_REQUEST to vctl (higher priority, 10 ms send
 *   timeout so a hung vctl cannot block the supervisor), log new events with slog2.
 * Resource manager thread: /dev/lifeline/state, read = one-line JSON (cat /dev/lifeline/state).
 *
 * Usage: supervisor [-c conf] [-P prio]
 */
#include <sys/iofunc.h> /* first: sets RESMGR_OCB_T */

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "core/sup_core.h"
#include "lf_conf.h"
#include "lf_ipc.h"
#include "lf_log.h"
#include "lf_shm.h"
#include "lf_time.h"

static struct lf_conf g_conf;
static struct sup_core g_core;

/* Snapshot for the resource manager thread, refreshed every tick under a sequence lock. */
static lf_seqlock g_snap_lock;
static struct lf_sup_snapshot g_snap;

/* ---------------------------------------------------------------- /dev/lifeline/state */
static int io_read(resmgr_context_t *ctp, io_read_t *msg, iofunc_ocb_t *ocb)
{
    int st = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (st != EOK) return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    static struct lf_sup_snapshot s;
    static char buf[1024];
    if (lf_seq_read(&g_snap_lock, &s, &g_snap, sizeof s, 100) != 0) return EAGAIN;
    const struct lf_event *last = s.event_count ? &s.events[s.event_count - 1] : NULL;
    int n = snprintf(buf, sizeof buf,
                     "{\"state\":\"%s\",\"availability\":%u,\"warning_level\":%u,\"telltales\":%u,"
                     "\"speed_kmh\":%.1f,\"off_road_ms\":%u,\"eyes_closed_ms\":%u,\"vats_ms\":%u,"
                     "\"phase_elapsed_ms\":%u,\"gaze_zone\":%u,\"face_conf\":%.2f,\"eye_conf\":%.2f,"
                     "\"gaze_conf\":%.2f,\"eye_open\":%.2f,\"yaw\":%.1f,\"pitch\":%.1f,\"vctl_phase\":%u,"
                     "\"vctl_misses\":%llu,\"results\":%u,\"last_event\":\"%s\"}\n",
                     sup_state_name(s.state), s.availability, s.warning_level, s.telltales, s.speed_mps * 3.6,
                     s.off_road_ms, s.eyes_closed_ms, s.vats_cumulative_ms, s.phase_elapsed_ms,
                     s.last_result.gaze_zone, s.last_result.face_conf, s.last_result.eye_conf,
                     s.last_result.gaze_conf,
                     s.last_result.eye_open_left > s.last_result.eye_open_right ? s.last_result.eye_open_left
                                                                                 : s.last_result.eye_open_right,
                     s.last_result.yaw_deg, s.last_result.pitch_deg, s.vctl.phase,
                     (unsigned long long)s.vctl.deadline_misses, s.results_received,
                     last ? sup_event_name(last->type) : "none");
    off_t off = ocb->offset;
    if (off >= n) {
        _IO_SET_READ_NBYTES(ctp, 0);
        return _RESMGR_NPARTS(0);
    }
    size_t len = (size_t)(n - off);
    if (len > msg->i.nbytes) len = msg->i.nbytes;
    ocb->offset += (off_t)len;
    _IO_SET_READ_NBYTES(ctp, len);
    return _RESMGR_PTR(ctp, buf + off, len);
}

static void *state_rm_thread(void *arg)
{
    (void)arg;
    lf_set_fifo(LF_PRIO_BRIDGE); /* readers are non-critical; messages raise it by priority inheritance */
    static resmgr_connect_funcs_t cf;
    static resmgr_io_funcs_t io;
    static iofunc_attr_t attr;
    dispatch_t *dpp = dispatch_create();
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cf, _RESMGR_IO_NFUNCS, &io);
    io.read = io_read;
    iofunc_attr_init(&attr, S_IFCHR | 0444, NULL, NULL);
    resmgr_attr_t ra;
    memset(&ra, 0, sizeof ra);
    ra.nparts_max = 1;
    ra.msg_max_size = 512;
    if (!dpp || resmgr_attach(dpp, &ra, LF_STATE_PATH, _FTYPE_ANY, 0, &cf, &io, &attr) == -1) {
        LF_ERR("resmgr_attach %s: %s", LF_STATE_PATH, strerror(errno));
        return NULL; /* the supervisor keeps working without its debug view */
    }
    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    for (;;) {
        dispatch_context_t *c = dispatch_block(ctp);
        if (c) {
            ctp = c;
            dispatch_handler(ctp);
        }
    }
    return NULL;
}

/* ---------------------------------------------------------------- vctl link */
static int g_vctl_coid = -1;

static int send_vctl(const struct sup_outputs *o, struct lf_vctl_status *st)
{
    if (g_vctl_coid == -1) {
        g_vctl_coid = name_open(LF_NAME_VCTL, 0);
        if (g_vctl_coid == -1) return -1;
        LF_INFO("connected to vctl");
    }
    struct lf_vctl_request rq;
    memset(&rq, 0, sizeof rq);
    rq.hdr.type = LF_VCTL_REQUEST;
    rq.hdr.version = LF_MSG_VERSION;
    rq.request = o->vctl_request;
    rq.reason = LF_EV_UNRESPONSIVE;
    rq.sup_state = o->state;
    rq.flags = o->request_flags;
    struct sigevent unblock;
    SIGEV_UNBLOCK_INIT(&unblock);
    uint64_t timeout = 10 * LF_NS_PER_MS;
    TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, &unblock, &timeout, NULL);
    if (MsgSend(g_vctl_coid, &rq, sizeof rq, st, sizeof *st) == -1) {
        LF_WARN("vctl request failed: %s", strerror(errno));
        name_close(g_vctl_coid);
        g_vctl_coid = -1;
        return -1;
    }
    return 0;
}

/* ---------------------------------------------------------------- main */
int main(int argc, char **argv)
{
    const char *conf_path = lf_conf_default_path();
    int prio = LF_PRIO_SUP, opt;
    while ((opt = getopt(argc, argv, "c:P:")) != -1) {
        switch (opt) {
        case 'c': conf_path = optarg; break;
        case 'P': prio = atoi(optarg); break;
        default:
            fprintf(stderr, "usage: %s [-c conf] [-P prio]\n", argv[0]);
            return 2;
        }
    }
    lf_log_init("supervisor", 0);
    char err[256];
    if (lf_conf_load(conf_path, &g_conf, err, sizeof err) != 0) {
        LF_ERR("config: %s", err); /* Requirement 4.11: refuse to start */
        return 1;
    }
    lf_conf_log(&g_conf);
    int rc = lf_set_fifo(prio);
    if (rc) LF_WARN("SCHED_FIFO %d: %s", prio, strerror(rc));

    struct lf_server srv;
    if (lf_server_attach(&srv, LF_NAME_SUP) != 0) {
        LF_ERR("name_attach %s: %s", LF_NAME_SUP, strerror(errno));
        return 1;
    }
    /* after name_attach: only the instance that owns the name publishes its identity */
    if (lf_proc_announce("supervisor") != 0) LF_WARN("announce: %s", strerror(errno));
    sup_init(&g_core, &g_conf, lf_now_ns());
    struct lf_period per;
    if (lf_period_init(&per, srv.self_coid, LF_PULSE_TIMER, prio, lf_ms_to_ns((uint32_t)g_conf.control_period_ms), 0)) {
        LF_ERR("timer: %s", strerror(errno));
        return 1;
    }
    pthread_t t;
    pthread_create(&t, NULL, state_rm_thread, NULL);

    const void *vp = NULL;
    rcvid_t ecall_rcvid = 0;
    int ecall_scoid = -1;
    struct sigevent ecall_ev;
    uint32_t logged = 0;
    LF_INFO("supervisor running at FIFO %d", prio);

    for (;;) {
        union {
            union lf_srv_any any;
            struct lf_dsm_result res;
            struct lf_frame_subscribe sub;
            uint8_t raw[256];
        } m;
        struct _msg_info info;
        size_t len = 0;
        long rcvid = lf_server_receive(&srv, &m, sizeof m, &info, &len);
        if (rcvid < 0) {
            LF_ERR("MsgReceive: %s", strerror(errno));
            return 1;
        }
        if (rcvid > 0) {
            if (m.any.hdr.version != LF_MSG_VERSION) {
                MsgError(rcvid, EPROTO);
            } else if (m.any.hdr.type == LF_DSM_RESULT && len >= sizeof m.res) {
                sup_on_result(&g_core, &m.res);
                struct lf_ack ack = { { LF_DSM_RESULT, LF_MSG_VERSION }, 0 };
                MsgReply(rcvid, 0, &ack, sizeof ack);
            } else if (m.any.hdr.type == LF_STATE_GET) {
                static struct lf_sup_snapshot snap;
                sup_snapshot(&g_core, lf_ms_to_ns((uint32_t)g_conf.event_summary_window_ms), &snap);
                MsgReply(rcvid, 0, &snap, sizeof snap);
            } else if (m.any.hdr.type == LF_SUBSCRIBE && len >= sizeof m.sub) {
                ecall_rcvid = rcvid;
                ecall_scoid = info.scoid;
                ecall_ev = m.sub.ev;
                struct lf_ack ack = { { LF_SUBSCRIBE, LF_MSG_VERSION }, 0 };
                MsgReply(rcvid, 0, &ack, sizeof ack);
                LF_INFO("ecall (pid %d) subscribed to the stopped notification", info.pid);
            } else {
                MsgError(rcvid, ENOSYS);
            }
            continue;
        }
        if (m.any.pulse.code == _PULSE_CODE_DISCONNECT) {
            if (info.scoid == ecall_scoid) {
                ecall_scoid = -1;
                ecall_rcvid = 0;
            }
            continue;
        }
        if (m.any.pulse.code != LF_PULSE_TIMER) continue;

        /* ---- 20 ms tick ---- */
        const uint64_t now = lf_now_ns();
        lf_period_tick(&per, now);
        if (!vp && lf_shm_open_ro(LF_SHM_VEHICLE, sizeof(struct lf_shm_vehicle), &vp) != 0) vp = NULL;
        if (vp) {
            const struct lf_shm_vehicle *v = vp;
            struct lf_vehicle_state vs;
            if (lf_seq_read(&v->lock, &vs, &v->st, sizeof vs, 8) == 0) sup_on_vehicle(&g_core, &vs);
        }
        struct sup_outputs out;
        sup_tick(&g_core, now, &out);
        struct lf_vctl_status st;
        if (send_vctl(&out, &st) == 0) sup_on_vctl(&g_core, &st, lf_now_ns());

        if (out.notify_stopped && ecall_rcvid) {
            if (MsgDeliverEvent(ecall_rcvid, &ecall_ev) == -1) LF_WARN("notify ecall: %s", strerror(errno));
        } else if (out.notify_stopped) {
            LF_WARN("standstill under EF but no ecall subscribed");
        }

        static struct lf_sup_snapshot snap;
        sup_snapshot(&g_core, lf_ms_to_ns((uint32_t)g_conf.event_summary_window_ms), &snap);
        lf_seq_write_begin(&g_snap_lock);
        g_snap = snap;
        lf_seq_write_end(&g_snap_lock);

        /* Log new events (a few per drive, not per tick). */
        while (logged < g_core.ev_count) {
            const struct lf_event *e = &g_core.ev[logged % SUP_EVENTS];
            if (e->type == LF_EV_STATE)
                LF_INFO("event state -> %s", sup_state_name(e->detail));
            else
                LF_INFO("event %s detail %u value %u", sup_event_name(e->type), e->detail, e->value);
            logged++;
        }
    }
}
