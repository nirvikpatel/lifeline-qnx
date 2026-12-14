#include "sup_core.h"

#include <string.h>

#define MS(x) ((uint64_t)(x) * 1000000ull)

static void log_ev(struct sup_core *s, uint16_t type, uint16_t detail, uint32_t value)
{
    struct lf_event *e = &s->ev[s->ev_count % SUP_EVENTS];
    e->t_ns = s->now;
    e->type = type;
    e->detail = detail;
    e->value = value;
    s->ev_count++;
}

static void set_state(struct sup_core *s, uint16_t st)
{
    if (s->state == st) return;
    s->state = st;
    s->state_since = s->now;
    log_ev(s, LF_EV_STATE, st, 0);
}

void sup_init(struct sup_core *s, const struct lf_conf *c, uint64_t now_ns)
{
    memset(s, 0, sizeof *s);
    s->long_dist = MS(c->long_distraction_ms);
    s->vats_window = MS(c->vats_window_ms);
    s->vats_cum = MS(c->vats_cumulative_ms);
    s->glance_tol = MS(c->glance_tolerance_ms);
    s->microsleep = MS(c->microsleep_ms);
    s->sleep = MS(c->sleep_ms);
    s->unresp_after_warn = MS(c->unresponsive_after_warning_ms);
    s->unresp_eyes_closed = MS(c->unresponsive_eyes_closed_ms);
    s->phase = MS(c->distinct_warning_phase_ms);
    s->ai_stale = MS(c->ai_stale_ms);
    s->degraded_after = MS(c->degraded_eye_conf_ms);
    s->recover = MS(c->recover_valid_ms);
    s->vctl_stale = MS((uint64_t)c->fallback_heartbeat_periods * (uint64_t)c->control_period_ms);
    s->min_speed_mps = (float)c->min_speed_kmh / 3.6f;
    s->face_conf_min = c->face_conf_min;
    s->eye_conf_min = c->eye_conf_min;
    s->gaze_conf_min = c->gaze_conf_min;
    s->eye_closed_max = c->eye_closed_max;
    s->now = now_ns;
    s->state = LF_SUP_CALIBRATING;
    s->state_since = now_ns;
    s->availability = LF_AVAIL_UNAVAILABLE; /* until results arrive */
    s->vctl_lost = 1;
}

/* ---------------------------------------------------------------- short distractions (10 s in 30 s) */
static void vats_add(struct sup_core *s, uint64_t t, uint64_t dt)
{
    const uint64_t b = t / SUP_VATS_BUCKET_NS;
    const unsigned i = (unsigned)(b % SUP_VATS_BUCKETS);
    if (s->vats_slot[i] != b) {
        s->vats_slot[i] = b;
        s->vats_ms[i] = 0;
    }
    s->vats_ms[i] += (uint32_t)(dt / 1000000ull);
}

static uint64_t vats_sum_ns(const struct sup_core *s)
{
    const uint64_t newest = s->ai_time / SUP_VATS_BUCKET_NS;
    const uint64_t span = s->vats_window / SUP_VATS_BUCKET_NS;
    uint64_t sum = 0;
    for (unsigned i = 0; i < SUP_VATS_BUCKETS; i++)
        if (s->vats_slot[i] + span > newest && s->vats_slot[i] <= newest) sum += s->vats_ms[i];
    return MS(sum);
}

static void vats_clear(struct sup_core *s)
{
    memset(s->vats_ms, 0, sizeof s->vats_ms);
}

/* ---------------------------------------------------------------- AI results */
static int face_valid(const struct sup_core *s, const struct lf_dsm_result *r)
{
    return r->face_present && !r->calibrating && r->face_conf >= s->face_conf_min;
}

void sup_on_result(struct sup_core *s, const struct lf_dsm_result *r)
{
    if (r->frame_arrival_ns <= s->ai_time) return; /* out of order or repeated: ignore */
    const uint64_t t = r->frame_arrival_ns;
    if (s->ai_time && t - s->ai_time > s->ai_stale) { /* after a gap, recovery windows start again */
        s->face_good_since = 0;
        s->eye_good_since = 0;
    }
    s->last = *r;
    s->results++;
    s->ai_time = t;

    /* Availability counts calibrating results as valid (the monitor works, it is just learning). */
    const int fa = r->face_present && r->face_conf >= s->face_conf_min;
    const int fv = face_valid(s, r);
    if (fa) {
        s->face_bad_since = 0;
        if (!s->face_good_since) s->face_good_since = t;
    } else {
        s->face_good_since = 0;
        if (!s->face_bad_since) s->face_bad_since = t;
    }
    const int eyes_conf_ok = fa && r->eye_conf >= s->eye_conf_min;
    if (eyes_conf_ok) {
        s->eye_bad_since = 0;
        if (!s->eye_good_since) s->eye_good_since = t;
    } else if (fa) { /* eye confidence low while the face is fine: towards degraded head-only */
        s->eye_good_since = 0;
        if (!s->eye_bad_since) s->eye_bad_since = t;
    }

    /* Gaze timer (Requirements 4.2-4.5). Low-confidence results neither advance nor reset it. */
    /* Sample and hold: the interval since the previous valid sample belongs to that sample's state, so
     * off-road time starts at the first off-road frame. A gap (invalid or missing results) is not counted. */
    const int gv = fv && r->gaze_conf >= s->gaze_conf_min && r->gaze_zone != LF_ZONE_UNKNOWN;
    if (gv) {
        if (s->gaze_last && t - s->gaze_last <= s->ai_stale) {
            const uint64_t dt = t - s->gaze_last;
            if (s->gaze_prev_off) {
                s->off_acc += dt;
                vats_add(s, t, dt);
            } else {
                s->on_run += dt;
                if (s->on_run >= s->glance_tol) {
                    s->off_acc = 0; /* back on the road for at least the glance tolerance */
                } else if (s->off_acc) {
                    s->off_acc += dt; /* a shorter return does not reset (and still counts) */
                    vats_add(s, t, dt);
                }
            }
        }
        s->gaze_last = t;
        s->gaze_prev_off = r->gaze_zone != LF_ZONE_ROAD;
        if (s->gaze_prev_off) s->on_run = 0;
    } else {
        s->gaze_last = 0;
    }

    /* Eye-closure timer (4.6, 4.7). Only with valid eyes (not in degraded head-only mode). */
    if (fv && eyes_conf_ok && s->availability != LF_AVAIL_DEGRADED_HEAD_ONLY) {
        /* Sample and hold, as for the gaze. Re-opening needs the glance tolerance (100 ms) of open readings
         * before the closure timer resets: single noisy "open" frames during a closure (pose check 2026-12-03)
         * must not cancel a microsleep; they count as closed time. */
        if (s->eye_last && t - s->eye_last <= s->ai_stale) {
            const uint64_t dt = t - s->eye_last;
            if (s->eye_prev_closed || s->closed_acc) s->closed_acc += dt;
            if (!s->eye_prev_closed) s->eye_open_run += dt;
        }
        s->eye_last = t;
        /* Mean of both eyes: one eye alone can read half-open when closed (pose check 2026-12-03: 0.38 / 0.23). */
        const float open = 0.5f * (r->eye_open_left + r->eye_open_right);
        s->eye_prev_closed = open < s->eye_closed_max;
        if (s->eye_prev_closed) s->eye_open_run = 0;
        s->eyes_open_valid = !s->eye_prev_closed && (s->closed_acc == 0 || s->eye_open_run >= s->glance_tol);
        if (s->eyes_open_valid) s->closed_acc = 0;
    } else {
        s->eye_last = 0;
    }
}

void sup_on_vehicle(struct sup_core *s, const struct lf_vehicle_state *v)
{
    s->speed_mps = v->speed_mps;
    s->lamps = v->lamps;
    s->fallback_active = v->cmd_source == LF_SRC_FALLBACK;
    s->fallback_stopped = s->fallback_active && v->brake_hold;
    s->ok_button = v->inputs_fresh && (v->input_flags & LF_IN_OK_BUTTON);
    s->pedal = v->inputs_fresh && (v->in_accelerator > 0.1f || v->in_brake > 0.1f);
}

void sup_on_vctl(struct sup_core *s, const struct lf_vctl_status *st, uint64_t now_ns)
{
    s->vctl = *st;
    s->vctl_rx = now_ns;
}

uint32_t sup_off_road_ms(const struct sup_core *s) { return (uint32_t)(s->off_acc / 1000000ull); }
uint32_t sup_eyes_closed_ms(const struct sup_core *s) { return (uint32_t)(s->closed_acc / 1000000ull); }
uint32_t sup_vats_ms(const struct sup_core *s) { return (uint32_t)(vats_sum_ns(s) / 1000000ull); }

/* ---------------------------------------------------------------- tick */
static void update_availability(struct sup_core *s)
{
    uint16_t a = s->availability;
    const int stale = !s->ai_time || s->now > s->ai_time + s->ai_stale;
    const int face_lost = s->face_bad_since && s->ai_time - s->face_bad_since >= s->degraded_after;
    if (stale || face_lost) {
        a = LF_AVAIL_UNAVAILABLE;
    } else if (a == LF_AVAIL_UNAVAILABLE) {
        if (s->face_good_since && s->ai_time - s->face_good_since >= s->recover) a = LF_AVAIL_AVAILABLE;
    }
    if (a != LF_AVAIL_UNAVAILABLE) {
        if (s->eye_bad_since && s->ai_time - s->eye_bad_since >= s->degraded_after) a = LF_AVAIL_DEGRADED_HEAD_ONLY;
        else if (a == LF_AVAIL_DEGRADED_HEAD_ONLY && s->eye_good_since && s->ai_time - s->eye_good_since >= s->recover)
            a = LF_AVAIL_AVAILABLE;
    }
    if (a != s->availability) {
        s->availability = a;
        log_ev(s, LF_EV_AVAILABILITY, a, 0);
        if (a != LF_AVAIL_AVAILABLE) { /* timers stop: they restart from zero when valid results return */
            s->eye_last = 0;
            if (a == LF_AVAIL_UNAVAILABLE) s->gaze_last = 0;
        }
        if (a == LF_AVAIL_DEGRADED_HEAD_ONLY) s->closed_acc = 0;
    }
}

static void reset_driver_timers(struct sup_core *s)
{
    s->off_acc = 0;
    s->on_run = 0;
    s->closed_acc = 0;
}

void sup_tick(struct sup_core *s, uint64_t now_ns, struct sup_outputs *out)
{
    s->now = now_ns;
    update_availability(s);

    const int vctl_ok = s->vctl_rx && now_ns - s->vctl_rx <= s->vctl_stale;
    if ((!vctl_ok) != s->vctl_lost) {
        s->vctl_lost = !vctl_ok;
        log_ev(s, s->vctl_lost ? LF_EV_VCTL_LOST : LF_EV_VCTL_BACK, 0, 0);
    }
    /* The EF is active if vctl says so, or if fallback_brake has taken over the actuators (then a restarted vctl
     * reports IDLE, which must not be read as a driver takeover). */
    const int ef_phase = s->vctl.phase == LF_PHASE_EF_ACTIVE || s->vctl.phase == LF_PHASE_EF_STOPPED ||
                         s->fallback_active;
    const int ef_stopped = (vctl_ok && s->vctl.phase == LF_PHASE_EF_STOPPED) || s->fallback_stopped;
    const int gated = s->speed_mps >= s->min_speed_mps;                   /* 4.10 */
    const int can_start = gated && s->availability != LF_AVAIL_UNAVAILABLE; /* 5.1: no new escalation */
    const int response = s->ok_button || (s->pedal && s->eyes_open_valid); /* 4.9 */
    const uint64_t in_state = now_ns - s->state_since;
    uint8_t notify = 0;

    switch (s->state) {
    case LF_SUP_CALIBRATING:
        if (s->results && !s->last.calibrating) {
            log_ev(s, LF_EV_CALIBRATED, 0, 0);
            set_state(s, LF_SUP_MONITORING);
        }
        break;
    case LF_SUP_MONITORING:
        if (!can_start) break;
        if (s->closed_acc >= s->microsleep) {
            log_ev(s, LF_EV_MICROSLEEP, 0, (uint32_t)(s->closed_acc / 1000000ull));
            set_state(s, LF_SUP_DROWSINESS_WARNING);
        } else if (s->off_acc >= s->long_dist) {
            log_ev(s, LF_EV_LONG_DISTRACTION, s->last.gaze_zone, sup_off_road_ms(s));
            s->warn_ai_start = s->ai_time;
            set_state(s, LF_SUP_DISTRACTION_WARNING);
        } else if (vats_sum_ns(s) >= s->vats_cum) {
            log_ev(s, LF_EV_SHORT_DISTRACTIONS, 0, sup_vats_ms(s));
            vats_clear(s);
            s->warn_ai_start = s->ai_time;
            set_state(s, LF_SUP_DISTRACTION_WARNING);
        }
        break;
    case LF_SUP_DISTRACTION_WARNING:
        if (!gated || response) {
            if (response) log_ev(s, LF_EV_DRIVER_RESPONSE, s->state, 0);
            reset_driver_timers(s);
            set_state(s, LF_SUP_MONITORING);
        } else if (s->off_acc == 0 && s->on_run >= s->glance_tol) {
            set_state(s, LF_SUP_MONITORING); /* gaze back on the road */
        } else if (s->closed_acc >= s->sleep) {
            log_ev(s, LF_EV_SLEEP, 0, sup_eyes_closed_ms(s));
            set_state(s, LF_SUP_SLEEP_WARNING);
        } else if (s->ai_time - s->warn_ai_start >= s->unresp_after_warn) {
            log_ev(s, LF_EV_UNRESPONSIVE, LF_SUP_DISTRACTION_WARNING, 0);
            set_state(s, LF_SUP_UNRESPONSIVE);
        }
        break;
    case LF_SUP_DROWSINESS_WARNING:
        if (!gated || response) {
            if (response) log_ev(s, LF_EV_DRIVER_RESPONSE, s->state, 0);
            reset_driver_timers(s);
            set_state(s, LF_SUP_MONITORING);
        } else if (s->closed_acc >= s->sleep) {
            log_ev(s, LF_EV_SLEEP, 0, sup_eyes_closed_ms(s));
            set_state(s, LF_SUP_SLEEP_WARNING);
        } else if (s->off_acc >= s->long_dist) {
            /* Gaze off the road for the long-distraction time while a drowsiness warning is shown (a head-down
             * phone glance also lowers the lids, live run 2026-12-07): the distraction warning must still come at
             * 3 s, and it starts the unresponsive timer. The eye-closure timer keeps running (sleep still wins). */
            log_ev(s, LF_EV_LONG_DISTRACTION, s->last.gaze_zone, sup_off_road_ms(s));
            s->warn_ai_start = s->ai_time;
            set_state(s, LF_SUP_DISTRACTION_WARNING);
        } else if (s->closed_acc == 0 && s->eyes_open_valid) {
            set_state(s, LF_SUP_MONITORING); /* eyes open again */
        }
        break;
    case LF_SUP_SLEEP_WARNING:
        if (!gated || (response && s->eyes_open_valid) || s->ok_button) {
            if (gated) log_ev(s, LF_EV_DRIVER_RESPONSE, s->state, 0);
            reset_driver_timers(s);
            set_state(s, LF_SUP_MONITORING);
        } else if (s->closed_acc >= s->unresp_eyes_closed) {
            log_ev(s, LF_EV_UNRESPONSIVE, LF_SUP_SLEEP_WARNING, sup_eyes_closed_ms(s));
            set_state(s, LF_SUP_UNRESPONSIVE);
        }
        break;
    case LF_SUP_UNRESPONSIVE: /* distinct warning phase (4.8), tick time */
        if (!gated || response) {
            if (response) log_ev(s, LF_EV_DRIVER_RESPONSE, s->state, 0);
            reset_driver_timers(s);
            set_state(s, LF_SUP_MONITORING);
        } else if (in_state >= s->phase) {
            log_ev(s, LF_EV_EF_REQUESTED, 0, (uint32_t)(in_state / 1000000ull));
            s->ef_seen_active = 0;
            set_state(s, LF_SUP_EMERGENCY_STOP);
        }
        break;
    case LF_SUP_EMERGENCY_STOP:
        if ((vctl_ok || s->fallback_active) && ef_phase && !s->ef_seen_active) {
            s->ef_seen_active = 1;
            log_ev(s, LF_EV_EF_ENGAGED, 0, (uint32_t)(in_state / 1000000ull));
        }
        if (ef_stopped) {
            log_ev(s, LF_EV_STANDSTILL, 0, (uint32_t)(in_state / 1000000ull));
            set_state(s, LF_SUP_STOPPED);
            notify = 1;
        } else if (vctl_ok && s->ef_seen_active && !ef_phase) {
            log_ev(s, LF_EV_EF_TAKEOVER_BY_DRIVER, 0, 0); /* vctl's takeover rule handed control back */
            reset_driver_timers(s);
            set_state(s, LF_SUP_MONITORING);
        }
        break;
    case LF_SUP_STOPPED:
        if (vctl_ok && !ef_phase && s->ok_button) { /* driver took over after the stop */
            reset_driver_timers(s);
            set_state(s, LF_SUP_MONITORING);
        }
        break;
    default:
        set_state(s, LF_SUP_MONITORING);
        break;
    }

    memset(out, 0, sizeof *out);
    out->state = s->state;
    out->availability = s->availability;
    out->notify_stopped = notify;
    out->vctl_request = s->state == LF_SUP_EMERGENCY_STOP ? LF_REQ_EF_ENGAGE : LF_REQ_NONE;
    if (s->eyes_open_valid && s->last.gaze_zone == LF_ZONE_ROAD && s->ai_time && now_ns <= s->ai_time + s->ai_stale)
        out->request_flags |= LF_VREQ_DRIVER_ATTENTIVE;
    if (s->availability == LF_AVAIL_UNAVAILABLE) out->telltales |= LF_TT_MONITORING_UNAVAILABLE;
    if (s->availability == LF_AVAIL_DEGRADED_HEAD_ONLY) out->telltales |= LF_TT_DEGRADED;
    if (!vctl_ok) out->telltales |= LF_TT_EF_UNAVAILABLE;
    if (ef_phase || s->state == LF_SUP_EMERGENCY_STOP || s->state == LF_SUP_STOPPED) out->telltales |= LF_TT_EF_ACTIVE;
    if (s->lamps & LF_LAMP_HAZARDS) out->telltales |= LF_TT_HAZARDS;
    switch (s->state) {
    case LF_SUP_DISTRACTION_WARNING: out->warning_level = 1; break;
    case LF_SUP_DROWSINESS_WARNING: out->warning_level = 2; break;
    case LF_SUP_SLEEP_WARNING:
    case LF_SUP_UNRESPONSIVE: out->warning_level = 3; break;
    case LF_SUP_EMERGENCY_STOP:
    case LF_SUP_STOPPED: out->warning_level = 4; break;
    default: out->warning_level = 0; break;
    }
    s->telltales = out->telltales;
    s->warning_level = out->warning_level;
}

void sup_snapshot(const struct sup_core *s, uint64_t window_ns, struct lf_sup_snapshot *o)
{
    memset(o, 0, sizeof *o);
    o->hdr.type = LF_STATE_GET;
    o->hdr.version = LF_MSG_VERSION;
    o->state = s->state;
    o->availability = s->availability;
    o->now_ns = s->now;
    o->state_since_ns = s->state_since;
    o->off_road_ms = sup_off_road_ms(s);
    o->eyes_closed_ms = sup_eyes_closed_ms(s);
    o->vats_cumulative_ms = sup_vats_ms(s);
    o->phase_elapsed_ms = s->state == LF_SUP_UNRESPONSIVE ? (uint32_t)((s->now - s->state_since) / 1000000ull) : 0;
    o->results_received = s->results;
    o->last_result = s->last;
    o->vctl = s->vctl;
    o->speed_mps = s->speed_mps;
    o->telltales = s->telltales;
    o->warning_level = s->warning_level;
    const uint32_t n = s->ev_count < SUP_EVENTS ? s->ev_count : SUP_EVENTS;
    uint32_t first = s->ev_count - n, k = 0;
    /* skip events older than the window, then keep at most LF_SNAPSHOT_EVENTS of the newest */
    while (first < s->ev_count && s->ev[first % SUP_EVENTS].t_ns + window_ns < s->now) first++;
    if (s->ev_count - first > LF_SNAPSHOT_EVENTS) first = s->ev_count - LF_SNAPSHOT_EVENTS;
    for (uint32_t i = first; i < s->ev_count; i++) o->events[k++] = s->ev[i % SUP_EVENTS];
    o->event_count = k;
}

const char *sup_state_name(unsigned st)
{
    static const char *names[] = { "CALIBRATING", "MONITORING", "DISTRACTION_WARNING", "DROWSINESS_WARNING",
                                   "SLEEP_WARNING", "UNRESPONSIVE", "EMERGENCY_STOP", "STOPPED" };
    return st < LF_SUP_STATE_COUNT ? names[st] : "?";
}

const char *sup_event_name(unsigned ev)
{
    static const char *names[] = { "none", "state", "availability", "long_distraction", "short_distractions",
                                   "microsleep", "sleep", "unresponsive", "driver_response", "ef_requested",
                                   "ef_engaged", "ef_takeover_by_driver", "standstill", "calibrated", "vctl_lost",
                                   "vctl_back" };
    return ev < LF_EV_COUNT ? names[ev] : "?";
}
