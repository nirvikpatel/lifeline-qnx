/* config/lifeline.conf: "key = value" lines, "#" starts a comment. Every key is required exactly once,
 * unknown keys are errors, and every value is range-checked. Processes refuse to start on any error
 * (Requirement 4.11). No allocation; safe to call before the process goes real-time. */
#ifndef LF_CONF_H
#define LF_CONF_H

#include <stddef.h>
#include <stdint.h>


#ifdef __cplusplus
extern "C" {
#endif
struct lf_conf {
    /* driver-state gating */
    int32_t min_speed_kmh;
    int32_t calibration_ms;
    /* distraction */
    int32_t long_distraction_ms;
    int32_t vats_window_ms;
    int32_t vats_cumulative_ms;
    int32_t glance_tolerance_ms;
    /* drowsiness and sleep */
    int32_t microsleep_ms;
    int32_t sleep_ms;
    /* unresponsive driver */
    int32_t unresponsive_after_warning_ms;
    int32_t unresponsive_eyes_closed_ms;
    int32_t distinct_warning_phase_ms;
    int32_t distinct_warning_phase_max_ms;
    /* availability */
    int32_t ai_stale_ms;
    int32_t degraded_eye_conf_ms;
    int32_t recover_valid_ms;
    int32_t unavailable_inform_max_ms;
    /* AI confidence thresholds */
    float face_conf_min;
    float eye_conf_min;
    float gaze_conf_min;
    /* dsm_ai eye and gaze estimation */
    float eye_closed_max;
    float face_presence_min;
    int32_t iris_yaw_gain_deg;
    int32_t iris_pitch_gain_deg;
    int32_t zone_road_yaw_deg;
    int32_t zone_road_pitch_up_deg;
    int32_t zone_road_pitch_down_deg;
    int32_t zone_cluster_pitch_deg;
    int32_t zone_mirror_yaw_deg;
    /* EF and Assisted Mode */
    int32_t control_period_ms;
    int32_t time_gap_min_ms;
    int32_t ef_decel_max_mps2_x10;
    int32_t ef_decel_gap_max_mps2_x10;
    int32_t ef_lane_offset_max_cm;
    int32_t ef_region;              /* lf_region_id: road profile (lane and shoulder widths, shoulder side) */
    int32_t ef_shoulder;            /* 1: move onto the hard shoulder before stopping (where speed allows) */
    int32_t ef_shoulder_min_kmh;    /* below this the EF stops in lane */
    int32_t fallback_decel_mps2_x10;
    int32_t fallback_heartbeat_periods;
    /* authority: user IDs allowed to command the vehicle (Requirement 9.4) */
    int32_t uid_vctl;
    int32_t uid_fallback;
    /* simulated vehicle */
    float sim_origin_lat_deg;
    float sim_origin_lon_deg;
    int32_t sim_start_speed_kmh;
    /* network */
    char psap_host[16]; /* dotted IPv4 */
    int32_t psap_port;
    int32_t camera_port;
    int32_t driver_input_port;
    int32_t dashboard_port;
    /* emergency record */
    int32_t ecall_send_max_ms;
    int32_t ecall_ack_timeout_ms;
    int32_t event_summary_window_ms;
};

/* Road profiles for the Emergency Function's minimal-risk manoeuvre. Offsets are lateral, + = left. */
enum lf_region_id { LF_REGION_EU = 0, LF_REGION_US = 1, LF_REGION_UK = 2, LF_REGION_COUNT };
struct lf_region {
    const char *key;       /* config value: eu, us, uk */
    const char *label;     /* dashboard text */
    float lane_w_m;        /* motorway lane width */
    float shoulder_w_m;    /* hard shoulder width */
    int side;              /* shoulder side: -1 right (right-hand traffic), +1 left */
};
const struct lf_region *lf_region_get(int32_t id);
/* Lateral offset of the shoulder centre from the ego (outer) lane centre, + = left. */
float lf_region_shoulder_offset_m(const struct lf_region *r);

/* Parse a whole config text. Returns 0, or -1 with a one-line reason (naming the line and key) in err. */
int lf_conf_parse(const char *text, struct lf_conf *c, char *err, size_t errlen);

/* Read and parse a file (at most 64 kB). */
int lf_conf_load(const char *path, struct lf_conf *c, char *err, size_t errlen);

/* LF_CONF from the environment, else /data/lifeline/config/lifeline.conf. */
const char *lf_conf_default_path(void);

/* Log every value in use (lf_log INFO). */
void lf_conf_log(const struct lf_conf *c);

#ifdef __cplusplus
}
#endif

#endif
