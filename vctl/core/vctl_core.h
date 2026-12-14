/* vctl core: Assisted Mode (lane centring + adaptive cruise) and the Emergency Function (Requirement 7).
 * Pure C: no QNX calls, no allocation. One call per 20 ms control period; unit-tested with the vehsim model.
 *
 * Phases: IDLE (driver drives) -> ASSIST on the rising edge of the Assisted Mode switch; ASSIST -> IDLE on
 * the switch going off or a driver override (brake, or steering beyond a threshold); any phase -> EF_ACTIVE
 * when the supervisor requests the EF; EF_ACTIVE -> EF_STOPPED at standstill; EF_* -> IDLE only by the
 * driver-takeover rule (I'm-OK button, or accelerator while the supervisor reports an attentive driver).
 * The EF is latched: supervisor requests cannot end it, and it does not depend on AI availability.
 */
#ifndef LF_VCTL_CORE_H
#define LF_VCTL_CORE_H

#include <stdint.h>

#include "lf_conf.h"
#include "lf_msg.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Minimal-risk manoeuvre of the EF (ef_shoulder = 1): hazards for VCTL_MRM_SIGNAL_S, then a smooth
 * (half-cosine) lateral move of VCTL_MRM_LC_S onto the hard shoulder of the configured region while braking
 * gently (VCTL_MRM_DECEL), then the normal stop on the shoulder. Below ef_shoulder_min_kmh it stops in lane. */
#define VCTL_MRM_SIGNAL_S 1.0f
#define VCTL_MRM_LC_S 5.0f
#define VCTL_MRM_DECEL 1.0f

enum vctl_mrm {
    VCTL_MRM_IN_LANE = 0,   /* stop in the lane (shoulder disabled, or too slow when the EF engaged) */
    VCTL_MRM_TO_SHOULDER,   /* signalling or moving onto the shoulder */
    VCTL_MRM_ON_SHOULDER,   /* on the shoulder: stopping there */
};

struct vctl_core {
    /* parameters */
    float dt, time_gap_min, ef_decel, ef_decel_gap, standstill_mps;
    int shoulder_enabled;
    float shoulder_min_mps, shoulder_offset_m;
    /* minimal-risk manoeuvre */
    uint16_t mrm;       /* vctl_mrm */
    float mrm_t;        /* time since the EF engaged */
    float mrm_y0;       /* lateral offset when the EF engaged */
    float y_ref;        /* current lateral reference (+ = left of the lane centre) */
    /* state */
    uint16_t phase;     /* lf_vctl_phase */
    uint16_t ef_reason;
    uint16_t prev_input_flags;
    float steer;        /* last steering command (rate limited) */
    float accel;        /* last acceleration command */
    float set_speed;
    uint32_t seq;
};

void vctl_init(struct vctl_core *c, const struct lf_conf *conf);

/* request: latest supervisor request (LF_REQ_*), req_flags: lf_vreq_flags. Fills *cmd; returns 1 if a
 * command must be sent to vehsim this cycle (always, so vehsim sees fresh commands; RELEASE in IDLE). */
int vctl_step(struct vctl_core *c, const struct lf_vehicle_state *v, uint16_t request, uint16_t reason,
              uint16_t req_flags, struct lf_actuate_cmd *cmd);

/* Controllers, exposed for tests. */
float vctl_lateral(const struct lf_vehicle_state *v);
/* Track a lateral reference y_ref (+ = left of the lane centre) moving at y_rate m/s. */
float vctl_lateral_to(const struct lf_vehicle_state *v, float y_ref, float y_rate);
/* Half-cosine lateral path from y0 to y1 over duration T: reference and its rate at time t (clamped). Shared
 * with fallback_brake, which finishes a manoeuvre the same way if vctl dies. */
void vctl_path(float y0, float y1, float t, float T, float *y, float *y_rate);
float vctl_longitudinal(const struct vctl_core *c, const struct lf_vehicle_state *v, float target_speed,
                        float max_decel);
/* Gap-keeping acceleration only (time-gap policy), unclamped. */
float vctl_gap_accel(const struct vctl_core *c, const struct lf_vehicle_state *v);

#ifdef __cplusplus
}
#endif

#endif
