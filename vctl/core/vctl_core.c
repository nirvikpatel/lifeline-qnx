#include "vctl_core.h"

#include <math.h>
#include <string.h>

#define WHEELBASE_M 2.8f    /* same as the plant; a real car would calibrate it */
#define STEER_MAX 0.5f
#define STEER_RATE 0.30f    /* rad/s road-wheel rate limit */
#define K_LAT 2.0f          /* Stanley gain on the lateral offset */
#define V_SOFT 2.0f         /* m/s, keeps the Stanley term finite at low speed */
#define K_SPEED 0.6f        /* 1/s speed controller gain */
#define K_GAP 0.25f         /* 1/s^2 gap error gain */
#define K_REL 0.7f          /* 1/s relative speed gain */
#define GAP_STANDSTILL_M 5.0f
#define ACC_MAX 1.5f        /* Assisted Mode acceleration limit */
#define OVERRIDE_STEER 0.3f /* driver steering input that overrides lane centring */

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

void vctl_init(struct vctl_core *c, const struct lf_conf *conf)
{
    memset(c, 0, sizeof *c);
    c->dt = (float)conf->control_period_ms / 1000.0f;
    c->time_gap_min = (float)conf->time_gap_min_ms / 1000.0f;
    c->ef_decel = (float)conf->ef_decel_max_mps2_x10 / 10.0f;
    c->ef_decel_gap = (float)conf->ef_decel_gap_max_mps2_x10 / 10.0f;
    c->standstill_mps = 0.1f;
    c->shoulder_enabled = conf->ef_shoulder != 0;
    c->shoulder_min_mps = (float)conf->ef_shoulder_min_kmh / 3.6f;
    c->shoulder_offset_m = lf_region_shoulder_offset_m(lf_region_get(conf->ef_region));
    c->phase = LF_PHASE_IDLE;
}

float vctl_lateral_to(const struct lf_vehicle_state *v, float y_ref, float y_rate)
{
    /* Kinematic feed-forward for the road curvature plus a Stanley term on heading and offset errors
     * (offset + = left, so a positive offset error steers right). While the reference moves, the desired
     * heading relative to the road is atan(y_rate / v). */
    const float ff = atanf(WHEELBASE_M * v->road_curvature);
    const float psi_d = atanf(y_rate / (v->speed_mps > 1.0f ? v->speed_mps : 1.0f));
    const float fb = -(v->heading_err_rad - psi_d) - atanf(K_LAT * (v->lane_offset_m - y_ref) / (v->speed_mps + V_SOFT));
    return clampf(ff + fb, -STEER_MAX, STEER_MAX);
}

float vctl_lateral(const struct lf_vehicle_state *v) { return vctl_lateral_to(v, 0.0f, 0.0f); }

void vctl_path(float y0, float y1, float t, float T, float *y, float *y_rate)
{
    const float pi = 3.14159265f;
    const float u = clampf(t / T, 0.0f, 1.0f);
    *y = y0 + (y1 - y0) * 0.5f * (1.0f - cosf(pi * u));
    *y_rate = (t > 0.0f && t < T) ? (y1 - y0) * 0.5f * pi / T * sinf(pi * u) : 0.0f;
}

float vctl_gap_accel(const struct vctl_core *c, const struct lf_vehicle_state *v)
{
    /* Constant time-gap policy: desired gap = standstill gap + time gap * speed. */
    const float desired = GAP_STANDSTILL_M + c->time_gap_min * v->speed_mps;
    return K_GAP * (v->lead_dist_m - desired) + K_REL * (v->lead_speed_mps - v->speed_mps);
}

float vctl_longitudinal(const struct vctl_core *c, const struct lf_vehicle_state *v, float target_speed,
                        float max_decel)
{
    float a = K_SPEED * (target_speed - v->speed_mps);
    if (v->lead_present) {
        const float a_gap = vctl_gap_accel(c, v);
        if (a_gap < a) a = a_gap;
    }
    return clampf(a, -max_decel, ACC_MAX);
}

static float rate_limit(struct vctl_core *c, float target)
{
    const float step = STEER_RATE * c->dt;
    c->steer += clampf(target - c->steer, -step, step);
    return c->steer;
}

int vctl_step(struct vctl_core *c, const struct lf_vehicle_state *v, uint16_t request, uint16_t reason,
              uint16_t req_flags, struct lf_actuate_cmd *cmd)
{
    const uint16_t rise = v->input_flags & ~c->prev_input_flags;
    c->prev_input_flags = v->input_flags;
    const int ef = c->phase == LF_PHASE_EF_ACTIVE || c->phase == LF_PHASE_EF_STOPPED;

    /* Phase transitions. */
    if (request == LF_REQ_EF_ENGAGE && !ef) {
        c->phase = LF_PHASE_EF_ACTIVE; /* engages in this period (Requirement 7.2) */
        c->ef_reason = reason;
        c->steer = v->steer_angle_rad; /* bumpless: start from the current wheel angle */
        c->mrm_t = 0;
        c->mrm_y0 = v->lane_offset_m;
        c->y_ref = 0;
        c->mrm = (c->shoulder_enabled && v->speed_mps >= c->shoulder_min_mps) ? VCTL_MRM_TO_SHOULDER : VCTL_MRM_IN_LANE;
    } else if (ef) {
        const int ok = v->inputs_fresh && (v->input_flags & LF_IN_OK_BUTTON);
        const int acc_attentive = v->inputs_fresh && v->in_accelerator > 0.1f && (req_flags & LF_VREQ_DRIVER_ATTENTIVE);
        if (ok || acc_attentive) c->phase = LF_PHASE_IDLE; /* 7.6: hand back, hazards off */
        else if (c->phase == LF_PHASE_EF_ACTIVE && v->speed_mps < c->standstill_mps) c->phase = LF_PHASE_EF_STOPPED;
    } else if (c->phase == LF_PHASE_IDLE) {
        if ((rise & LF_IN_ASSIST_ON) && v->inputs_fresh) {
            c->phase = LF_PHASE_ASSIST;
            c->steer = v->steer_angle_rad;
        }
    } else if (c->phase == LF_PHASE_ASSIST) {
        const int off = !(v->input_flags & LF_IN_ASSIST_ON) && v->inputs_fresh;
        const int override = v->inputs_fresh && (v->in_brake > 0.1f || fabsf(v->in_steering) > OVERRIDE_STEER);
        if (off || override) c->phase = LF_PHASE_IDLE;
    }

    memset(cmd, 0, sizeof *cmd);
    cmd->source = LF_SRC_VCTL;
    cmd->seq = ++c->seq;
    switch (c->phase) {
    case LF_PHASE_ASSIST: {
        float a = vctl_longitudinal(c, v, v->set_speed_mps, c->ef_decel_gap);
        if (v->inputs_fresh && v->in_accelerator > 0.1f) {
            const float drv = v->in_accelerator * 3.0f; /* driver may accelerate above the ACC command */
            if (drv > a) a = drv;
        }
        cmd->steer_angle_rad = rate_limit(c, vctl_lateral(v));
        cmd->accel_mps2 = a;
        break;
    }
    case LF_PHASE_EF_ACTIVE: {
        /* Ramp to standstill at <= ef_decel (3.0 m/s^2); up to ef_decel_gap (6.0) only if the gap needs it.
         * Below about 2 m/s the decel tapers (0.8 m/s^2 floor) so the car stops without a jolt. */
        float a = -clampf(0.6f * v->speed_mps, 0.8f, c->ef_decel);
        float y_rate = 0.0f;
        c->mrm_t += c->dt;
        if (c->mrm == VCTL_MRM_TO_SHOULDER) {
            /* Hazards first, then the lane change, braking gently so there is speed left to steer with. */
            vctl_path(c->mrm_y0, c->shoulder_offset_m, c->mrm_t - VCTL_MRM_SIGNAL_S, VCTL_MRM_LC_S, &c->y_ref, &y_rate);
            if (a < -VCTL_MRM_DECEL) a = -VCTL_MRM_DECEL;
            if (c->mrm_t >= VCTL_MRM_SIGNAL_S + VCTL_MRM_LC_S) c->mrm = VCTL_MRM_ON_SHOULDER;
        } else if (c->mrm == VCTL_MRM_ON_SHOULDER) {
            c->y_ref = c->shoulder_offset_m;
        }
        /* The lead car is in our lane: keep the gap until we are on the shoulder. */
        if (v->lead_present && c->mrm != VCTL_MRM_ON_SHOULDER) {
            const float a_gap = vctl_gap_accel(c, v);
            if (a_gap < a) a = clampf(a_gap, -c->ef_decel_gap, 0.0f);
        }
        cmd->steer_angle_rad = rate_limit(c, vctl_lateral_to(v, c->y_ref, y_rate));
        cmd->accel_mps2 = a;
        cmd->flags = LF_ACT_HAZARDS;
        break;
    }
    case LF_PHASE_EF_STOPPED:
        cmd->steer_angle_rad = c->steer;
        cmd->accel_mps2 = -c->ef_decel;
        cmd->flags = LF_ACT_HAZARDS | LF_ACT_BRAKE_HOLD | LF_ACT_DOORS_UNLOCK; /* 7.5 */
        break;
    default: /* IDLE: the driver drives */
        cmd->flags = LF_ACT_RELEASE;
        c->steer = v->steer_angle_rad;
        c->mrm = VCTL_MRM_IN_LANE;
        c->y_ref = 0;
        break;
    }
    c->accel = cmd->accel_mps2;
    return 1;
}
