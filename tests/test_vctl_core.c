/* vctl core in closed loop with the vehsim model (Task 7.2): EF on straight and curved roads, gap keeping,
 * deceleration limits, Assisted Mode convergence, takeover and latching. Plant at 10 ms, controller at 20 ms. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../vctl/core/vctl_core.h"
#include "../vehsim/core/vehmodel.h"
#include "lf_test.h"

static struct lf_conf g_conf;

struct loop {
    struct vm_world w;
    struct vctl_core c;
    struct lf_actuate_cmd cmd;
    uint16_t in_flags;
    float in_acc, in_brake, in_steer, set_speed;
    uint16_t request, req_flags;
    /* measured */
    float max_offset, min_accel, min_time_gap, max_lat_acc, min_offset_seen, max_offset_seen;
    double t;
};

static void state_of(const struct loop *L, struct lf_vehicle_state *s)
{
    memset(s, 0, sizeof *s);
    s->speed_mps = L->w.ego.v;
    s->accel_mps2 = L->w.ego.a;
    s->steer_angle_rad = L->w.ego.delta;
    s->lane_offset_m = L->w.ego.offset;
    s->heading_err_rad = L->w.ego.heading_err;
    s->road_curvature = L->w.ego.curvature;
    s->lead_present = (uint8_t)L->w.lead.present;
    s->lead_dist_m = vm_lead_gap(&L->w);
    s->lead_speed_mps = L->w.lead.v;
    s->inputs_fresh = 1;
    s->input_flags = L->in_flags;
    s->in_accelerator = L->in_acc;
    s->in_brake = L->in_brake;
    s->in_steering = L->in_steer;
    s->set_speed_mps = L->set_speed;
}

static void loop_init(struct loop *L, float v0, int curved, float lead_gap, float lead_v)
{
    memset(L, 0, sizeof *L);
    if (curved) {
        L->w.road.n = 1;
        L->w.road.seg[0].length_m = 5000;
        L->w.road.seg[0].curvature = 1.0f / 600.0f;
        vm_road_init(&L->w.road);
    } else {
        vm_road_straight(&L->w.road, 20000);
    }
    vm_world_init(&L->w, v0, lead_gap, lead_v);
    vctl_init(&L->c, &g_conf);
    L->min_time_gap = 1e9f;
}

static void loop_run(struct loop *L, double seconds)
{
    const int cycles = (int)(seconds / 0.02 + 0.5);
    for (int i = 0; i < cycles; i++) {
        struct lf_vehicle_state s;
        state_of(L, &s);
        vctl_step(&L->c, &s, L->request, LF_EV_UNRESPONSIVE, L->req_flags, &L->cmd);
        struct vm_cmd vc;
        if (L->cmd.flags & LF_ACT_RELEASE) {
            vc = vm_driver_cmd(L->in_steer, L->in_acc, L->in_brake, L->w.ego.v);
        } else {
            vc.steer_rad = L->cmd.steer_angle_rad;
            vc.accel_mps2 = L->cmd.accel_mps2;
            vc.brake_hold = (L->cmd.flags & LF_ACT_BRAKE_HOLD) != 0;
        }
        for (int k = 0; k < 2; k++) {
            vm_step(&L->w, &vc, 0.01f);
            if (fabsf(L->w.ego.offset) > L->max_offset) L->max_offset = fabsf(L->w.ego.offset);
            if (L->w.ego.offset < L->min_offset_seen) L->min_offset_seen = L->w.ego.offset;
            if (L->w.ego.offset > L->max_offset_seen) L->max_offset_seen = L->w.ego.offset;
            const float ay = fabsf(L->w.ego.v * L->w.ego.v * tanf(L->w.ego.delta) / VM_WHEELBASE_M - L->w.ego.v * L->w.ego.v * L->w.ego.curvature);
            if (ay > L->max_lat_acc) L->max_lat_acc = ay;
            if (L->w.ego.a < L->min_accel) L->min_accel = L->w.ego.a;
            if (L->w.lead.present && L->w.ego.v > 2.0f) {
                const float tg = vm_lead_gap(&L->w) / L->w.ego.v;
                if (tg < L->min_time_gap) L->min_time_gap = tg;
            }
        }
        L->t += 0.02;
    }
}

static void test_ef_straight_stop(void)
{
    struct loop L;
    loop_init(&L, 25.0f, 0, 0, 0);
    L.w.ego.y += 0.3; /* start 0.3 m left of the centre */
    L.request = LF_REQ_EF_ENGAGE;
    loop_run(&L, 0.02);
    CHECK_INT(L.c.phase, LF_PHASE_EF_ACTIVE); /* engaged within one control period */
    CHECK(L.cmd.flags & LF_ACT_HAZARDS);
    L.request = LF_REQ_NONE; /* latched: no further request needed */
    loop_run(&L, 20);
    printf("  straight: stopped %d, max offset %.3f m, min accel %.2f m/s^2\n", L.w.ego.v < 0.05f, L.max_offset,
           L.min_accel);
    CHECK(L.w.ego.v < 0.05f);
    CHECK_INT(L.c.phase, LF_PHASE_EF_STOPPED);
    CHECK(L.max_offset <= 0.5f);
    CHECK(fabsf(L.w.ego.offset) < 0.1f);
    CHECK(L.min_accel >= -3.05f); /* Requirement 7.4: at most 3.0 m/s^2 without a lead */
    CHECK((L.cmd.flags & (LF_ACT_BRAKE_HOLD | LF_ACT_DOORS_UNLOCK | LF_ACT_HAZARDS)) ==
          (LF_ACT_BRAKE_HOLD | LF_ACT_DOORS_UNLOCK | LF_ACT_HAZARDS));
}

static void test_ef_curve(void)
{
    struct loop L;
    loop_init(&L, 30.0f, 1, 0, 0); /* 108 km/h on a 600 m radius */
    /* Settle in Assisted Mode on the curve first, then engage the EF. */
    L.in_flags = LF_IN_ASSIST_ON;
    L.set_speed = 30.0f;
    loop_run(&L, 10);
    L.max_offset = 0;
    L.request = LF_REQ_EF_ENGAGE;
    loop_run(&L, 20);
    printf("  curve R600: max offset during EF %.3f m, min accel %.2f\n", L.max_offset, L.min_accel);
    CHECK(L.w.ego.v < 0.05f);
    CHECK(L.max_offset <= 0.5f);
}

static void test_ef_gap_keeping(void)
{
    struct loop L;
    loop_init(&L, 25.0f, 0, 45.0f, 25.0f);
    /* Lead brakes from 25 m/s to standstill at 4 m/s^2 starting at t = 1 s, harder than the EF ramp. */
    struct vm_profile_pt p[] = { { 0, 25.0f }, { 1.0f, 25.0f }, { 7.25f, 0.0f } };
    vm_lead_profile(&L.w, p, 3);
    L.request = LF_REQ_EF_ENGAGE;
    loop_run(&L, 20);
    printf("  lead braking 4 m/s^2: min time gap %.2f s, final gap %.1f m, min accel %.2f\n", L.min_time_gap,
           vm_lead_gap(&L.w), L.min_accel);
    CHECK(L.w.ego.v < 0.05f);
    CHECK(vm_lead_gap(&L.w) > 2.0f);
    CHECK(L.min_accel >= -6.05f);    /* never beyond the 6.0 m/s^2 gap-keeping limit */
    CHECK(L.min_time_gap >= 1.2f);   /* close to the 1.5 s target while closing in */
}

static void test_ef_lead_far_ahead_uses_normal_ramp(void)
{
    /* A lead far ahead and faster than us must not make the EF brake harder than 3.0 m/s^2 (regression:
     * the gap helper used to add a speed term towards 0 km/h, which braked at 6.0 m/s^2). */
    struct loop L;
    loop_init(&L, 25.0f, 0, 65.0f, 23.6f);
    L.request = LF_REQ_EF_ENGAGE;
    loop_run(&L, 20);
    printf("  lead 65 m ahead: min accel %.2f\n", L.min_accel);
    CHECK(L.w.ego.v < 0.05f);
    CHECK(L.min_accel >= -3.05f);
}

static void test_assist_speed_and_gap(void)
{
    struct loop L;
    loop_init(&L, 20.0f, 0, 0, 0);
    L.w.ego.y -= 0.4;
    L.in_flags = LF_IN_ASSIST_ON;
    L.set_speed = 25.0f;
    loop_run(&L, 30);
    CHECK_INT(L.c.phase, LF_PHASE_ASSIST);
    CHECK_NEAR(L.w.ego.v, 25.0, 0.5);
    CHECK(fabsf(L.w.ego.offset) < 0.1f);

    loop_init(&L, 25.0f, 0, 60.0f, 20.0f); /* slower lead */
    L.in_flags = LF_IN_ASSIST_ON;
    L.set_speed = 25.0f;
    loop_run(&L, 60);
    const float want = 5.0f + 1.5f * 20.0f;
    printf("  ACC behind a 72 km/h lead: speed %.2f m/s, gap %.1f m (target %.1f)\n", L.w.ego.v, vm_lead_gap(&L.w), want);
    CHECK_NEAR(L.w.ego.v, 20.0, 0.5);
    CHECK_NEAR(vm_lead_gap(&L.w), want, 3.0);
}

static void test_assist_driver_override(void)
{
    struct loop L;
    loop_init(&L, 25.0f, 0, 0, 0);
    L.in_flags = LF_IN_ASSIST_ON;
    L.set_speed = 25.0f;
    loop_run(&L, 1);
    CHECK_INT(L.c.phase, LF_PHASE_ASSIST);
    L.in_brake = 0.5f; /* braking hands control back */
    loop_run(&L, 0.04);
    CHECK_INT(L.c.phase, LF_PHASE_IDLE);
    CHECK(L.cmd.flags & LF_ACT_RELEASE);
    L.in_brake = 0;
    loop_run(&L, 1); /* switch still on, but re-engagement needs a new rising edge */
    CHECK_INT(L.c.phase, LF_PHASE_IDLE);
}

static void test_ef_takeover_rules(void)
{
    struct loop L;
    loop_init(&L, 25.0f, 0, 0, 0);
    L.request = LF_REQ_EF_ENGAGE;
    loop_run(&L, 1);
    L.request = LF_REQ_EF_CANCEL; /* the supervisor cannot cancel an engaged EF */
    loop_run(&L, 0.2);
    CHECK_INT(L.c.phase, LF_PHASE_EF_ACTIVE);
    L.in_acc = 0.6f; /* accelerator without an attentive driver: ignored */
    loop_run(&L, 0.2);
    CHECK_INT(L.c.phase, LF_PHASE_EF_ACTIVE);
    L.req_flags = LF_VREQ_DRIVER_ATTENTIVE; /* eyes open on the road + accelerator: handed back */
    loop_run(&L, 0.04);
    CHECK_INT(L.c.phase, LF_PHASE_IDLE);
    CHECK(!(L.cmd.flags & LF_ACT_HAZARDS));

    loop_init(&L, 25.0f, 0, 0, 0);
    L.request = LF_REQ_EF_ENGAGE;
    loop_run(&L, 1);
    L.request = LF_REQ_NONE;
    L.in_flags = LF_IN_OK_BUTTON;
    loop_run(&L, 0.04);
    CHECK_INT(L.c.phase, LF_PHASE_IDLE);
}

/* ---------------------------------------------------------------- minimal-risk manoeuvre to the shoulder */
static int mrm_run(int region, float v0, int curved, float lead_gap, float lead_v, struct loop *L)
{
    g_conf.ef_shoulder = 1;
    g_conf.ef_region = region;
    loop_init(L, v0, curved, lead_gap, lead_v);
    if (curved) { /* settle on the curve first */
        L->in_flags = LF_IN_ASSIST_ON;
        L->set_speed = v0;
        loop_run(L, 10);
        L->max_lat_acc = 0;
        L->min_offset_seen = L->max_offset_seen = L->w.ego.offset;
    }
    L->request = LF_REQ_EF_ENGAGE;
    loop_run(L, 0.02);
    const int mrm = L->c.mrm;
    L->request = LF_REQ_NONE;
    loop_run(L, 30);
    g_conf.ef_shoulder = 0;
    return mrm;
}

static void check_on_shoulder(const struct loop *L, int region, const char *what)
{
    const float target = lf_region_shoulder_offset_m(lf_region_get(region));
    const float over = target < 0 ? target - L->min_offset_seen : L->max_offset_seen - target;
    printf("  %s: target %.2f m, final %.2f m, overshoot %.2f m, max lateral accel %.2f m/s^2, min accel %.2f\n",
           what, target, L->w.ego.offset, over, L->max_lat_acc, L->min_accel);
    CHECK(L->w.ego.v < 0.05f);
    CHECK_INT(L->c.phase, LF_PHASE_EF_STOPPED);
    CHECK_INT(L->c.mrm, VCTL_MRM_ON_SHOULDER);
    CHECK_NEAR(L->w.ego.offset, target, 0.15);
    CHECK(over <= 0.2f);               /* never past the shoulder centre by more than 0.2 m */
    CHECK(L->max_lat_acc <= 1.5f);     /* comfortable lane change */
    CHECK(L->min_accel >= -3.05f);
}

static void test_mrm_shoulder_regions(void)
{
    struct loop L;
    CHECK_INT(mrm_run(LF_REGION_EU, 25.0f, 0, 0, 0, &L), VCTL_MRM_TO_SHOULDER);
    check_on_shoulder(&L, LF_REGION_EU, "EU 90 km/h, shoulder on the right");
    CHECK(L.w.ego.offset < -2.5f);
    mrm_run(LF_REGION_US, 31.0f, 0, 0, 0, &L);
    check_on_shoulder(&L, LF_REGION_US, "US 70 mph, 10 ft shoulder on the right");
    CHECK(L.w.ego.offset < -3.0f);
    mrm_run(LF_REGION_UK, 31.0f, 0, 0, 0, &L);
    check_on_shoulder(&L, LF_REGION_UK, "UK 70 mph, shoulder on the left");
    CHECK(L.w.ego.offset > 3.0f);
}

static void test_mrm_curve(void)
{
    struct loop L;
    mrm_run(LF_REGION_EU, 30.0f, 1, 0, 0, &L);
    check_on_shoulder(&L, LF_REGION_EU, "EU 108 km/h on a 600 m left curve");
}

static void test_mrm_too_slow_stays_in_lane(void)
{
    struct loop L;
    CHECK_INT(mrm_run(LF_REGION_EU, 12.0f, 0, 0, 0, &L), VCTL_MRM_IN_LANE); /* 43 km/h < 50 km/h */
    printf("  43 km/h: stopped in lane, max offset %.3f m\n", L.max_offset);
    CHECK(L.w.ego.v < 0.05f);
    CHECK(L.max_offset <= 0.5f);
}

static void test_mrm_lead_braking(void)
{
    /* Lead in our lane brakes hard while we signal: gap keeping wins until we are on the shoulder. */
    struct loop L;
    g_conf.ef_shoulder = 1;
    g_conf.ef_region = LF_REGION_EU;
    loop_init(&L, 25.0f, 0, 45.0f, 25.0f);
    struct vm_profile_pt p[] = { { 0, 25.0f }, { 0.5f, 25.0f }, { 6.75f, 0.0f } };
    vm_lead_profile(&L.w, p, 3);
    L.request = LF_REQ_EF_ENGAGE;
    loop_run(&L, 30);
    g_conf.ef_shoulder = 0;
    printf("  lead braking 4 m/s^2 during the manoeuvre: final gap %.1f m, min accel %.2f, final offset %.2f m\n",
           vm_lead_gap(&L.w), L.min_accel, L.w.ego.offset);
    CHECK(L.w.ego.v < 0.05f);
    CHECK(vm_lead_gap(&L.w) > 2.0f);
    CHECK(L.min_accel >= -6.05f);
}

static void test_path_shape(void)
{
    float y, r;
    vctl_path(0, -3, -1, 5, &y, &r);
    CHECK_NEAR(y, 0, 1e-6); CHECK_NEAR(r, 0, 1e-6);
    vctl_path(0, -3, 2.5f, 5, &y, &r);
    CHECK_NEAR(y, -1.5, 1e-5); CHECK(r < 0);
    vctl_path(0, -3, 9, 5, &y, &r);
    CHECK_NEAR(y, -3, 1e-6); CHECK_NEAR(r, 0, 1e-6);
    CHECK_NEAR(lf_region_shoulder_offset_m(lf_region_get(LF_REGION_EU)), -3.0, 1e-5);
    CHECK_NEAR(lf_region_shoulder_offset_m(lf_region_get(LF_REGION_US)), -3.355, 1e-4);
    CHECK_NEAR(lf_region_shoulder_offset_m(lf_region_get(LF_REGION_UK)), 3.475, 1e-4);
}

static void test_lateral_signs(void)
{
    struct lf_vehicle_state s;
    memset(&s, 0, sizeof s);
    s.speed_mps = 20;
    s.lane_offset_m = 0.5f; /* left of the centre: steer right (negative) */
    CHECK(vctl_lateral(&s) < 0);
    s.lane_offset_m = 0;
    s.heading_err_rad = -0.02f; /* pointing right: steer left */
    CHECK(vctl_lateral(&s) > 0);
    s.heading_err_rad = 0;
    s.road_curvature = 1.0f / 500.0f; /* left curve: feed-forward left */
    CHECK_NEAR(vctl_lateral(&s), atanf(2.8f / 500.0f), 1e-6);
}

int main(void)
{
    char err[256];
    if (lf_conf_load("config/lifeline.conf", &g_conf, err, sizeof err) != 0) {
        fprintf(stderr, "%s\n", err);
        return 2;
    }
    g_conf.ef_shoulder = 0; /* the in-lane tests below; the shoulder tests switch it on */
    RUN(test_lateral_signs);
    RUN(test_path_shape);
    RUN(test_ef_straight_stop);
    RUN(test_ef_curve);
    RUN(test_ef_gap_keeping);
    RUN(test_ef_lead_far_ahead_uses_normal_ramp);
    RUN(test_assist_speed_and_gap);
    RUN(test_assist_driver_override);
    RUN(test_ef_takeover_rules);
    RUN(test_mrm_shoulder_regions);
    RUN(test_mrm_curve);
    RUN(test_mrm_too_slow_stays_in_lane);
    RUN(test_mrm_lead_braking);
    TEST_DONE("test_vctl_core");
}
