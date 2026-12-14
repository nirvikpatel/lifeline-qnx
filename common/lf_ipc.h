/* QNX IPC helpers: named servers, periodic pulse timers, scheduling. QNX only.
 *
 * Periodic timers use a one-shot CLOCK_MONOTONIC absolute timer that is re-armed for the next release on
 * every wake-up (G1, evidence/g1: the interval timer runs about 0.06 % slow on the VMware VM, the re-armed
 * absolute timer does not drift). Lateness = wake time - scheduled release time.
 */
#ifndef LF_IPC_H
#define LF_IPC_H

#include <stdint.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/siginfo.h>
#include <time.h>

#include "lf_msg.h"


#ifdef __cplusplus
extern "C" {
#endif
/* Starting priorities from design.md (process table). Task 11 tunes them; SLM may override with its own
 * settings, and each process also accepts -P. */
enum lf_prio {
    LF_PRIO_VEHSIM = 60,
    LF_PRIO_VEHSIM_INPUT = 24,
    LF_PRIO_FALLBACK = 55,
    LF_PRIO_VCTL = 50,
    LF_PRIO_SUP = 45,
    LF_PRIO_ECALL = 26,
    LF_PRIO_CAMRX = 22,
    LF_PRIO_AI_HIGH = 18,
    LF_PRIO_AI_LOW = 6,
    LF_PRIO_BRIDGE = 10,
};

#define LF_NAME_CAMRX "lifeline/camrx"

/* Subscribe to notification pulses from a server of higher priority: dsm_ai -> camrx (new frame),
 * ecall -> supervisor (stopped). ev must be registered with MsgRegisterEvent() for the connection to the
 * server, which then delivers it with MsgDeliverEvent() and never blocks. Reply: struct lf_ack. */
#define LF_FRAME_SUBSCRIBE 0x1004
#define LF_SUBSCRIBE LF_FRAME_SUBSCRIBE
struct lf_frame_subscribe {
    struct lf_msg_hdr hdr;
    uint32_t reserved;
    struct sigevent ev;
};

/* Actuator interface of vehsim: devctl(fd, DCMD_LF_ACTUATE, &cmd, sizeof cmd, NULL) on
 * /dev/lifeline/vehicle. Returns EOK if accepted, EPERM if the client's user ID may not command the vehicle
 * (or does not match cmd.source), EINVAL if a value is out of range. */
#define LF_VEHICLE_PATH "/dev/lifeline/vehicle"
#define LF_STATE_PATH "/dev/lifeline/state"
#include <devctl.h>
#define DCMD_LF_ACTUATE __DIOT(_DCMD_MISC, 0x51, struct lf_actuate_cmd)

/* Set the calling thread to SCHED_FIFO prio. Returns 0 or an errno value. */
int lf_set_fifo(int prio);

/* Publish this process's pid, user ID and main-thread scheduling in /lifeline_proc_<name> (lf_shm.h) for the
 * dashboard. Call after the scheduling is set. Returns 0 or -1 with errno; callers only log a failure. */
int lf_proc_announce(const char *name);

/* ---------------------------------------------------------------- named server */
/* Every server message buffer must be at least this big and start with a union of these. */
union lf_srv_any {
    struct _pulse pulse;
    struct _io_connect connect; /* sent by name_open() */
    struct lf_msg_hdr hdr;
};

struct lf_server {
    name_attach_t *att;
    int self_coid; /* side-channel connection to our own channel, for timer pulses */
};

/* name_attach(name) plus a self connection. Returns 0 or -1 with errno set. */
int lf_server_attach(struct lf_server *s, const char *name);

/* MsgReceive that answers name_open() connects and cleans up disconnects itself.
 * Returns: > 0 rcvid of an application message (buf starts with lf_msg_hdr, *len = bytes received);
 *          0   an application pulse in buf (struct _pulse), or a disconnect (code _PULSE_CODE_DISCONNECT,
 *              scoid in info->scoid, already detached) so callers can drop per-client state;
 *          -1  error (errno). */
long lf_server_receive(struct lf_server *s, void *buf, size_t size, struct _msg_info *info, size_t *len);

/* ---------------------------------------------------------------- periodic timer */
struct lf_period {
    timer_t tid;
    uint64_t period_ns;
    uint64_t next_ns;      /* scheduled time of the next release */
    uint64_t releases;     /* releases handled */
    uint64_t skipped;      /* releases that passed while we were not running (each also a deadline miss) */
    uint64_t misses;       /* releases with lateness >= period */
    int64_t last_lateness_ns;
    int64_t max_lateness_ns;
};

/* Timer that sends pulse `code` at priority `prio` on coid, first release at start_ns (0 = now + period).
 * Returns 0 or -1 with errno. */
int lf_period_init(struct lf_period *p, int coid, int code, int prio, uint64_t period_ns, uint64_t start_ns);

/* Call when the timer pulse arrives. Records lateness against the scheduled release, re-arms for the next
 * release after now (counting skipped ones) and returns the scheduled release time just handled. */
uint64_t lf_period_tick(struct lf_period *p, uint64_t now_ns);

#ifdef __cplusplus
}
#endif

#endif
