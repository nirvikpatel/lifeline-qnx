/* Supervisor core tests with a fake clock (Task 6.3): every threshold, glance tolerance, low confidence,
 * short distractions, speed gating, responses, availability. Uses the shipped config/lifeline.conf. */
#include <stdio.h>
#include <string.h>

#include "../supervisor/core/sup_core.h"
#include "lf_test.h"

#define MSN 1000000ull
#define FRAME_NS 66666667ull /* 15 fps */
#define TICK_NS (20 * MSN)

static struct lf_conf g_conf;

struct sim {
    struct sup_core s;
    struct sup_outputs out;
    uint64_t now, next_frame;
    uint32_t seq;
    /* what the AI reports */
    int face, calibrating, ai_running;
    float face_conf, eye_conf, gaze_conf, eye_open;
    uint8_t zone;
    /* vehicle and vctl */
    float speed;
    uint16_t phase;
    int ok_button, pedal, vctl_running, fallback, brake_hold;
};

static void sim_init(struct sim *m)
{
    memset(m, 0, sizeof *m);
    m->now = 1000 * MSN;
    sup_init(&m->s, &g_conf, m->now);
    m->next_frame = m->now;
    m->face = 1;
    m->ai_running = 1;
    m->vctl_running = 1;
    m->face_conf = m->eye_conf = m->gaze_conf = 0.9f;
    m->eye_open = 0.9f;
    m->zone = LF_ZONE_ROAD;
    m->speed = 25.0f; /* 90 km/h */
    m->phase = LF_PHASE_ASSIST;
}

/* Advance by ms in 20 ms ticks; results arrive at 15 fps (arrival = frame time). */
static void run(struct sim *m, uint32_t ms)
{
    const uint64_t end = m->now + ms * MSN;
    while (m->now < end) {
        m->now += TICK_NS;
        while (m->ai_running && m->next_frame <= m->now) {
            struct lf_dsm_result r;
            memset(&r, 0, sizeof r);
            r.frame_seq = ++m->seq;
            r.frame_arrival_ns = m->next_frame;
            r.face_present = (uint8_t)m->face;
            r.calibrating = (uint8_t)m->calibrating;
            r.face_conf = m->face_conf;
            r.eye_conf = m->eye_conf;
            r.gaze_conf = m->gaze_conf;
            r.eye_open_left = r.eye_open_right = m->eye_open;
            r.gaze_zone = m->zone;
            sup_on_result(&m->s, &r);
            m->next_frame += FRAME_NS;
        }
        if (!m->ai_running) m->next_frame = m->now;
        struct lf_vehicle_state v;
        memset(&v, 0, sizeof v);
        v.speed_mps = m->speed;
        v.inputs_fresh = 1;
        v.input_flags = m->ok_button ? LF_IN_OK_BUTTON : 0;
        v.in_accelerator = m->pedal ? 0.5f : 0.0f;
        v.cmd_source = m->fallback ? LF_SRC_FALLBACK : LF_SRC_VCTL;
        v.brake_hold = (uint8_t)m->brake_hold;
        sup_on_vehicle(&m->s, &v);
        if (m->vctl_running) {
            struct lf_vctl_status st;
            memset(&st, 0, sizeof st);
            st.phase = m->phase;
            sup_on_vctl(&m->s, &st, m->now);
        }
        sup_tick(&m->s, m->now, &m->out);
    }
}

/* Run until the state becomes `st` (max ms); returns elapsed ms or -1. */
static int run_until(struct sim *m, uint16_t st, uint32_t max_ms)
{
    for (uint32_t t = 0; t <= max_ms; t += 20) {
        if (m->out.state == st) return (int)t;
        run(m, 20);
    }
    return -1;
}

static void monitoring(struct sim *m)
{
    sim_init(m);
    run(m, 1200); /* availability needs 1 s of valid results */
}

static void test_calibration_then_monitoring(void)
{
    struct sim m;
    sim_init(&m);
    m.calibrating = 1;
    m.zone = LF_ZONE_LAP_PHONE;
    run(&m, 5000);
    CHECK_INT(m.out.state, LF_SUP_CALIBRATING); /* no warnings while calibrating */
    CHECK_INT(m.out.warning_level, 0);
    CHECK_INT(m.out.availability, LF_AVAIL_AVAILABLE);
    m.calibrating = 0;
    m.zone = LF_ZONE_ROAD;
    run(&m, 100);
    CHECK_INT(m.out.state, LF_SUP_MONITORING);
}

static void test_long_distraction_at_3s(void)
{
    struct sim m;
    monitoring(&m);
    CHECK_INT(m.out.state, LF_SUP_MONITORING);
    m.zone = LF_ZONE_LAP_PHONE;
    const int t = run_until(&m, LF_SUP_DISTRACTION_WARNING, 5000);
    printf("  long distraction warning after %d ms\n", t);
    CHECK(t >= 3000 && t <= 3000 + 67 + 20); /* threshold + one frame + one tick */
    CHECK_INT(m.out.warning_level, 1);
}

/* Deliver exactly n frames with the current settings (ticks continue in between). */
static void run_frames(struct sim *m, uint32_t n)
{
    const uint32_t target = m->seq + n;
    while (m->seq < target) run(m, 20); /* a 20 ms tick delivers at most one 15 fps frame */
}

static void test_glance_tolerance(void)
{
    struct sim m;
    monitoring(&m);
    m.zone = LF_ZONE_LAP_PHONE;
    run(&m, 2000);
    m.zone = LF_ZONE_ROAD;
    run_frames(&m, 1); /* one frame (67 ms) back on the road: under the 100 ms tolerance, no reset */
    m.zone = LF_ZONE_LAP_PHONE;
    run(&m, 1100);
    CHECK_INT(m.out.state, LF_SUP_DISTRACTION_WARNING);

    monitoring(&m);
    m.zone = LF_ZONE_LAP_PHONE;
    run(&m, 2000);
    m.zone = LF_ZONE_ROAD;
    run(&m, 300); /* a real return: resets */
    m.zone = LF_ZONE_LAP_PHONE;
    run(&m, 1500);
    CHECK_INT(m.out.state, LF_SUP_MONITORING);
}

static void test_low_confidence_freezes(void)
{
    struct sim m;
    monitoring(&m);
    m.zone = LF_ZONE_LAP_PHONE;
    run(&m, 2000);
    m.gaze_conf = 0.2f; /* untrusted gaze: neither advance nor reset */
    run(&m, 3000);
    CHECK_INT(m.out.state, LF_SUP_MONITORING);
    CHECK(sup_off_road_ms(&m.s) >= 1900 && sup_off_road_ms(&m.s) <= 2100);
    m.gaze_conf = 0.9f;
    m.zone = LF_ZONE_ROAD; /* low confidence with "road" must not reset either: check by staying off-road */
    m.zone = LF_ZONE_LAP_PHONE;
    const int t = run_until(&m, LF_SUP_DISTRACTION_WARNING, 3000);
    CHECK(t >= 900 && t <= 1200);
}

static void test_short_distractions_10s_in_30s(void)
{
    struct sim m;
    monitoring(&m);
    int t = 0, warned = -1;
    for (int i = 0; i < 8 && warned < 0; i++) { /* 2.5 s away, 1.0 s back */
        m.zone = LF_ZONE_INFOTAINMENT;
        for (int k = 0; k < 125 && warned < 0; k++, t += 20) {
            run(&m, 20);
            if (m.out.state == LF_SUP_DISTRACTION_WARNING) warned = t;
        }
        m.zone = LF_ZONE_ROAD;
        for (int k = 0; k < 50 && warned < 0; k++, t += 20) {
            run(&m, 20);
            if (m.out.state == LF_SUP_DISTRACTION_WARNING) warned = t;
        }
    }
    printf("  short-distraction warning after %d ms (4 x 2.5 s away)\n", warned);
    /* 10 s off-road reached during the 4th glance: 3 x 3.5 s + 2.5 s = 13.0 s */
    CHECK(warned >= 12900 && warned <= 13200);
    CHECK_INT(m.s.ev[(m.s.ev_count - 2) % SUP_EVENTS].type, LF_EV_SHORT_DISTRACTIONS);
}

static void test_eyes_microsleep_sleep_unresponsive_ef(void)
{
    struct sim m;
    monitoring(&m);
    m.eye_open = 0.05f;
    int t = run_until(&m, LF_SUP_DROWSINESS_WARNING, 3000);
    printf("  microsleep after %d ms\n", t);
    CHECK(t >= 1000 && t <= 1090);
    t += run_until(&m, LF_SUP_SLEEP_WARNING, 5000);
    printf("  sleep after %d ms\n", t);
    CHECK(t >= 3000 && t <= 3090);
    CHECK_INT(m.out.warning_level, 3);
    t += run_until(&m, LF_SUP_UNRESPONSIVE, 5000);
    printf("  unresponsive after %d ms\n", t);
    CHECK(t >= 6000 && t <= 6090);
    CHECK_INT(m.out.vctl_request, LF_REQ_NONE);
    const int p = run_until(&m, LF_SUP_EMERGENCY_STOP, 6000);
    printf("  EF requested %d ms after the distinct warning phase started\n", p);
    CHECK(p >= 3000 && p <= 3020); /* <= 5.0 s required */
    CHECK_INT(m.out.vctl_request, LF_REQ_EF_ENGAGE);
    CHECK_INT(m.out.warning_level, 4);
}

static void test_unresponsive_after_distraction_warning(void)
{
    struct sim m;
    monitoring(&m);
    m.zone = LF_ZONE_LAP_PHONE;
    int t = run_until(&m, LF_SUP_DISTRACTION_WARNING, 5000);
    const int u = run_until(&m, LF_SUP_UNRESPONSIVE, 5000);
    printf("  distraction warning %d ms, unresponsive %d ms later\n", t, u);
    CHECK(u >= 2950 && u <= 3090);
}

static void test_responses_cancel(void)
{
    struct sim m;
    monitoring(&m);
    m.eye_open = 0.05f;
    run_until(&m, LF_SUP_UNRESPONSIVE, 8000);
    CHECK_INT(m.out.state, LF_SUP_UNRESPONSIVE);
    run(&m, 1000);
    m.ok_button = 1; /* I'm OK during the distinct warning phase */
    run(&m, 40);
    CHECK_INT(m.out.state, LF_SUP_MONITORING);
    CHECK_INT(m.out.vctl_request, LF_REQ_NONE);

    /* Pedal counts only with open eyes. */
    monitoring(&m);
    m.zone = LF_ZONE_LAP_PHONE;
    run_until(&m, LF_SUP_DISTRACTION_WARNING, 5000);
    m.eye_open = 0.05f;
    run(&m, 200);
    m.pedal = 1;
    run(&m, 100);
    CHECK_INT(m.out.state, LF_SUP_DISTRACTION_WARNING);
    m.eye_open = 0.9f; /* eyes must be open for the glance tolerance (100 ms) before they count */
    run(&m, 200);
    CHECK_INT(m.out.state, LF_SUP_MONITORING);
}

static void test_speed_gating(void)
{
    struct sim m;
    monitoring(&m);
    m.speed = 15 / 3.6f;
    m.zone = LF_ZONE_LAP_PHONE;
    m.eye_open = 0.05f;
    run(&m, 10000);
    CHECK_INT(m.out.state, LF_SUP_MONITORING);
    CHECK_INT(m.out.warning_level, 0);
    m.speed = 25.0f; /* timers ran meanwhile: warnings come at once when speed is reached */
    run(&m, 40);
    CHECK(m.out.state != LF_SUP_MONITORING);
}

static void test_unavailable_on_stale_ai(void)
{
    struct sim m;
    monitoring(&m);
    m.ai_running = 0;
    int t = 0;
    while (m.out.availability != LF_AVAIL_UNAVAILABLE && t < 1000) {
        run(&m, 20);
        t += 20;
    }
    printf("  unavailable %d ms after the last result\n", t);
    /* 250 ms after the last result (which arrived up to one frame before the stop) plus one tick */
    CHECK(t >= 250 - 67 && t <= 270);
    CHECK(m.out.telltales & LF_TT_MONITORING_UNAVAILABLE);
    /* No new escalation while unavailable. */
    m.eye_open = 0.05f;
    run(&m, 3000);
    CHECK_INT(m.out.state, LF_SUP_MONITORING);
    /* Recovery after 1 s of valid results. */
    m.ai_running = 1;
    m.eye_open = 0.9f;
    m.next_frame = m.now;
    run(&m, 900);
    CHECK_INT(m.out.availability, LF_AVAIL_UNAVAILABLE);
    run(&m, 200);
    CHECK_INT(m.out.availability, LF_AVAIL_AVAILABLE);
}

static void test_degraded_head_only(void)
{
    struct sim m;
    monitoring(&m);
    m.eye_conf = 0.2f;
    run(&m, 1900);
    CHECK_INT(m.out.availability, LF_AVAIL_AVAILABLE);
    run(&m, 200);
    CHECK_INT(m.out.availability, LF_AVAIL_DEGRADED_HEAD_ONLY);
    CHECK(m.out.telltales & LF_TT_DEGRADED);
    /* Head-pose distraction detection continues. */
    m.zone = LF_ZONE_LAP_PHONE;
    const int t = run_until(&m, LF_SUP_DISTRACTION_WARNING, 4000);
    CHECK(t >= 3000 && t <= 3100);
    /* Eyes measurable again for 1 s: back to available. */
    m.zone = LF_ZONE_ROAD;
    m.eye_conf = 0.9f;
    run(&m, 1100);
    CHECK_INT(m.out.availability, LF_AVAIL_AVAILABLE);
}

static void test_ef_engaged_stopped_and_vctl_lost(void)
{
    struct sim m;
    monitoring(&m);
    m.eye_open = 0.05f;
    run_until(&m, LF_SUP_EMERGENCY_STOP, 12000);
    CHECK_INT(m.out.state, LF_SUP_EMERGENCY_STOP);
    m.phase = LF_PHASE_EF_ACTIVE;
    run(&m, 40);
    m.ai_running = 0; /* AI dies during the EF: the stop continues */
    run(&m, 2000);
    CHECK_INT(m.out.state, LF_SUP_EMERGENCY_STOP);
    CHECK_INT(m.out.vctl_request, LF_REQ_EF_ENGAGE);
    m.phase = LF_PHASE_EF_STOPPED;
    run(&m, 20);
    CHECK_INT(m.out.state, LF_SUP_STOPPED);
    CHECK_INT(m.out.notify_stopped, 1);
    run(&m, 20);
    CHECK_INT(m.out.notify_stopped, 0);
    m.vctl_running = 0;
    run(&m, 100);
    CHECK(m.out.telltales & LF_TT_EF_UNAVAILABLE);
}

static void test_fallback_takeover_is_not_a_driver_takeover(void)
{
    struct sim m;
    monitoring(&m);
    m.eye_open = 0.05f;
    run_until(&m, LF_SUP_EMERGENCY_STOP, 12000);
    m.phase = LF_PHASE_EF_ACTIVE;
    run(&m, 100);
    /* vctl killed: fallback_brake takes over; SLM restarts vctl, which reports IDLE. */
    m.fallback = 1;
    m.phase = LF_PHASE_IDLE;
    run(&m, 1000);
    CHECK_INT(m.out.state, LF_SUP_EMERGENCY_STOP);
    CHECK(m.out.telltales & LF_TT_EF_ACTIVE);
    m.speed = 0;
    m.brake_hold = 1;
    run(&m, 20);
    CHECK_INT(m.out.state, LF_SUP_STOPPED);
    CHECK_INT(m.out.notify_stopped, 1);
}

static void test_snapshot_events(void)
{
    struct sim m;
    monitoring(&m);
    m.zone = LF_ZONE_LAP_PHONE;
    run_until(&m, LF_SUP_DISTRACTION_WARNING, 5000);
    struct lf_sup_snapshot snap;
    sup_snapshot(&m.s, 30000 * MSN, &snap);
    CHECK_INT(snap.state, LF_SUP_DISTRACTION_WARNING);
    CHECK(snap.event_count >= 2);
    CHECK_INT(snap.events[snap.event_count - 1].type, LF_EV_STATE);
    CHECK_INT(snap.events[snap.event_count - 2].type, LF_EV_LONG_DISTRACTION);
    CHECK(snap.off_road_ms >= 3000);
    CHECK_INT(snap.warning_level, 1);
}

static void test_distraction_during_drowsiness_warning(void)
{
    /* Head-down phone glance read as off road with low lids: microsleep at 1 s, but the distraction warning
     * must still come at 3 s of off-road gaze (live run 2026-12-07 got it only at 5.1 s). */
    struct sim m;
    monitoring(&m);
    m.zone = LF_ZONE_LAP_PHONE;
    m.eye_open = 0.2f;
    const int t1 = run_until(&m, LF_SUP_DROWSINESS_WARNING, 2000);
    run(&m, 500);
    m.eye_conf = 0.3f; /* head further down: eyes unreliable, the closure timer freezes (live run: at 2.3 s) */
    const int t2 = run_until(&m, LF_SUP_DISTRACTION_WARNING, 4000) + 500;
    printf("  drowsiness warning after %d ms, distraction warning %d ms later\n", t1, t2);
    CHECK(t1 >= 1000 && t1 <= 1100);
    CHECK(t1 + t2 >= 3000 && t1 + t2 <= 3000 + 67 + 20);
    CHECK_INT(m.out.warning_level, 1);
    m.eye_open = 0.9f;
    m.eye_conf = 0.9f;
    m.zone = LF_ZONE_ROAD;  /* back to the road: warning ends */
    CHECK(run_until(&m, LF_SUP_MONITORING, 1000) >= 0);
}

static void test_noisy_open_frames_do_not_cancel_microsleep(void)
{
    /* Eyes closed with one stray "open" reading every 5th frame (seen on the webcam): still a microsleep. */
    struct sim m;
    monitoring(&m);
    int t = -1;
    for (int k = 0; k < 30 && t < 0; k++) {
        m.eye_open = 0.05f;
        run_frames(&m, 4);
        m.eye_open = 0.9f;
        run_frames(&m, 1);
        if (m.out.state == LF_SUP_DROWSINESS_WARNING) t = k;
    }
    CHECK(t >= 0);
    /* A real re-opening (3 frames, 200 ms) does reset the timer. */
    monitoring(&m);
    m.eye_open = 0.05f;
    run(&m, 700);
    m.eye_open = 0.9f;
    run(&m, 200);
    m.eye_open = 0.05f;
    run(&m, 700);
    CHECK_INT(m.out.state, LF_SUP_MONITORING);
}

int main(void)
{
    char err[256];
    if (lf_conf_load("config/lifeline.conf", &g_conf, err, sizeof err) != 0) {
        fprintf(stderr, "%s\n", err);
        return 2;
    }
    RUN(test_calibration_then_monitoring);
    RUN(test_long_distraction_at_3s);
    RUN(test_glance_tolerance);
    RUN(test_low_confidence_freezes);
    RUN(test_short_distractions_10s_in_30s);
    RUN(test_eyes_microsleep_sleep_unresponsive_ef);
    RUN(test_unresponsive_after_distraction_warning);
    RUN(test_responses_cancel);
    RUN(test_speed_gating);
    RUN(test_unavailable_on_stale_ai);
    RUN(test_degraded_head_only);
    RUN(test_ef_engaged_stopped_and_vctl_lost);
    RUN(test_fallback_takeover_is_not_a_driver_takeover);
    RUN(test_noisy_open_frames_do_not_cancel_microsleep);
    RUN(test_distraction_during_drowsiness_warning);
    RUN(test_snapshot_events);
    TEST_DONE("test_sup_core");
}
