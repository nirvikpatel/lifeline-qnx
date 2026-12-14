/* Supervisor core: driver-state classification and monitoring availability (Requirements 4 and 5).
 * Pure C: no QNX calls, no allocation, no I/O. Time is injected (CLOCK_MONOTONIC ns); unit-tested on the VM.
 *
 * Two time bases (design.md):
 *  - driver-state timers (off-road, eye closure, short-distraction window, "not back 3 s after the warning")
 *    advance with frame arrival times of valid AI results, so a stalled or untrusted AI cannot advance them;
 *  - availability and the distinct warning phase use the tick time, so a missing AI is detected and an
 *    unresponsive driver gets the EF within the configured phase even if the AI then fails.
 */
#ifndef LF_SUP_CORE_H
#define LF_SUP_CORE_H

#include <stdint.h>

#include "lf_conf.h"
#include "lf_msg.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SUP_EVENTS 256u
#define SUP_VATS_BUCKETS 600u /* 50 ms buckets: 30 s window */
#define SUP_VATS_BUCKET_NS 50000000ull

struct sup_outputs {
    uint16_t vctl_request;  /* lf_vctl_req to send this tick */
    uint16_t request_flags; /* lf_vreq_flags */
    uint16_t state;         /* lf_sup_state */
    uint16_t availability;  /* lf_availability */
    uint32_t telltales;     /* lf_telltale */
    uint32_t warning_level; /* 0 none, 1 distraction, 2 drowsiness, 3 urgent, 4 EF active */
    uint8_t notify_stopped; /* 1 on the tick the car reached standstill under the EF */
};

struct sup_core {
    /* parameters (ns, from lf_conf) */
    uint64_t long_dist, vats_window, vats_cum, glance_tol, microsleep, sleep, unresp_after_warn,
        unresp_eyes_closed, phase, ai_stale, degraded_after, recover, vctl_stale;
    float min_speed_mps, face_conf_min, eye_conf_min, gaze_conf_min, eye_closed_max;

    uint16_t state;
    uint64_t state_since;   /* tick time */
    uint16_t availability;
    uint64_t now;           /* last tick */

    /* latest inputs */
    struct lf_dsm_result last;
    uint32_t results;
    uint64_t ai_time;          /* frame arrival time of the newest result (any validity) */
    float speed_mps;
    uint8_t lamps;
    uint8_t ok_button, pedal;  /* from the vehicle state (driver inputs, fresh only) */
    struct lf_vctl_status vctl;
    uint64_t vctl_rx;          /* tick time of the last vctl status (0 = never) */
    int vctl_lost;

    /* gaze */
    uint64_t gaze_last;        /* arrival time of the previous valid gaze result (0 = none / frozen) */
    uint64_t off_acc;          /* continuous off-road time (glance tolerance applied) */
    uint64_t on_run;           /* current on-road run */
    int gaze_prev_off;         /* previous valid gaze sample was off the road */
    int eye_prev_closed;       /* previous valid eye sample was closed */
    uint64_t eye_open_run;     /* current run of open eye samples */
    uint32_t vats_ms[SUP_VATS_BUCKETS];
    uint64_t vats_slot[SUP_VATS_BUCKETS]; /* absolute bucket number stored in each slot */
    /* eyes */
    uint64_t eye_last;
    uint64_t closed_acc;
    int eyes_open_valid;       /* latest valid eye result was open */
    /* availability */
    uint64_t face_bad_since, face_good_since, eye_bad_since, eye_good_since;
    /* escalation */
    uint64_t warn_ai_start;    /* ai_time when the distraction warning started */
    int ef_seen_active;
    uint32_t telltales, warning_level; /* as of the last tick */
    int fallback_active, fallback_stopped; /* vehsim reports fallback_brake as the command source */

    /* event log (ring) */
    struct lf_event ev[SUP_EVENTS];
    uint32_t ev_count;         /* total ever logged */
};

void sup_init(struct sup_core *s, const struct lf_conf *c, uint64_t now_ns);
void sup_on_result(struct sup_core *s, const struct lf_dsm_result *r);
void sup_on_vehicle(struct sup_core *s, const struct lf_vehicle_state *v);
void sup_on_vctl(struct sup_core *s, const struct lf_vctl_status *st, uint64_t now_ns);
void sup_tick(struct sup_core *s, uint64_t now_ns, struct sup_outputs *out);

/* Running timers in ms for the dashboard. */
uint32_t sup_off_road_ms(const struct sup_core *s);
uint32_t sup_eyes_closed_ms(const struct sup_core *s);
uint32_t sup_vats_ms(const struct sup_core *s);

/* Full snapshot for LF_STATE_GET; events from the last window_ns, oldest first, at most LF_SNAPSHOT_EVENTS. */
void sup_snapshot(const struct sup_core *s, uint64_t window_ns, struct lf_sup_snapshot *out);

const char *sup_state_name(unsigned st);
const char *sup_event_name(unsigned ev);

#ifdef __cplusplus
}
#endif

#endif
