/* Lifeline message and data definitions shared by all processes (design.md, "Data Models").
 * Every IPC message starts with struct lf_msg_hdr { type, version }. Network structs are little-endian
 * (x86_64 host and target) and have fixed sizes checked below. Times are CLOCK_MONOTONIC ns on QNX.
 * No QNX headers here, so the file also builds with a host compiler for unit tests.
 */
#ifndef LF_MSG_H
#define LF_MSG_H

#include <stdint.h>


#ifdef __cplusplus
extern "C" {
#endif
#define LF_MSG_VERSION 1u

/* Message types. QNX reserves 0.._IO_MAX (0x1FF) for I/O messages on resource-manager channels, and
 * name_attach() channels receive _IO_CONNECT, so ours start at 0x1000. */
enum lf_msg_type {
    LF_DSM_RESULT = 0x1001,   /* dsm_ai -> supervisor; reply: lf_ack */
    LF_VCTL_REQUEST = 0x1002, /* supervisor -> vctl; reply: lf_vctl_status */
    LF_STATE_GET = 0x1003,    /* ecall, bridge -> supervisor; reply: lf_sup_snapshot */
};

/* Pulse codes (QNX _PULSE_CODE_MINAVAIL is 0; codes 0..127 are free for applications). */
enum lf_pulse_code {
    LF_PULSE_TIMER = 1,   /* periodic timer of the receiving process */
    LF_PULSE_FRAME = 2,   /* camrx -> dsm_ai, value = slot index */
    LF_PULSE_STOPPED = 3, /* supervisor -> ecall */
    LF_PULSE_DEATH = 4,   /* procmgr death notification */
};

/* Registered names (name_attach / name_open). */
#define LF_NAME_SUP "lifeline/sup"
#define LF_NAME_VCTL "lifeline/vctl"

struct lf_msg_hdr {
    uint16_t type;
    uint16_t version;
};

struct lf_ack {
    struct lf_msg_hdr hdr;
    int32_t status; /* 0 = accepted, negative = rejected (errno-style) */
};

/* ---------------------------------------------------------------- camera frames (TCP 5600) */
#define LF_FRAME_MAGIC 0x4D52464Cu /* 'LFRM' */
#define LF_FRAME_VERSION 1u
#define LF_FMT_JPEG 1u
#define LF_FMT_RGB24 2u
#define LF_FMT_ECHO 0xFFFFu
#define LF_FRAME_MAX_W 1280u
#define LF_FRAME_MAX_H 720u
#define LF_FRAME_MAX_PAYLOAD (LF_FRAME_MAX_W * LF_FRAME_MAX_H * 3u)

struct lf_frame_hdr {
    uint32_t magic;
    uint16_t version;
    uint16_t format;      /* LF_FMT_* */
    uint32_t seq;
    uint32_t payload_len; /* RGB24: exactly w*h*3; JPEG: 1..w*h*3; echo: 0 */
    uint64_t sender_ts_ns; /* host clock, informational only */
    uint16_t width;
    uint16_t height;
    uint32_t reserved;
};

/* ---------------------------------------------------------------- driver inputs (TCP 5601) */
#define LF_INPUT_MAGIC 0x4944464Cu /* 'LFDI' */
#define LF_INPUT_VERSION 1u
enum lf_input_flags {
    LF_IN_ASSIST_ON = 1u << 0,   /* Assisted Mode switch position */
    LF_IN_OK_BUTTON = 1u << 1,   /* I'm-OK button held */
    LF_IN_SET_UP = 1u << 2,      /* set speed + (edge-triggered by vehsim) */
    LF_IN_SET_DOWN = 1u << 3,    /* set speed - */
    LF_IN_ALL = 0xFu,
};

struct lf_driver_inputs {
    uint32_t magic;
    uint16_t version;
    uint16_t flags;       /* lf_input_flags */
    uint32_t seq;
    float steering;       /* -1 (full left) .. 1 (full right) */
    float accelerator;    /* 0..1 */
    float brake;          /* 0..1 */
    uint64_t sender_ts_ns; /* host clock, informational only */
};

/* ---------------------------------------------------------------- AI result */
enum lf_gaze_zone {
    LF_ZONE_ROAD = 0,
    LF_ZONE_CLUSTER,
    LF_ZONE_MIRROR_LEFT,
    LF_ZONE_MIRROR_RIGHT,
    LF_ZONE_INFOTAINMENT,
    LF_ZONE_LAP_PHONE,
    LF_ZONE_OTHER,
    LF_ZONE_UNKNOWN,
    LF_ZONE_COUNT
};

struct lf_dsm_result {
    struct lf_msg_hdr hdr;  /* LF_DSM_RESULT */
    uint32_t frame_seq;
    uint64_t frame_arrival_ns; /* camrx arrival time: the reference for all driver-state timers */
    uint64_t result_ns;        /* when dsm_ai finished */
    uint32_t processing_us;
    uint8_t face_present;
    uint8_t calibrating;    /* 1 during the 30 s calibration */
    uint8_t gaze_zone;      /* lf_gaze_zone */
    uint8_t reserved;
    float face_conf;        /* 0..1, includes the head-pose fit residual */
    float eye_open_left;    /* 0 closed .. 1 open */
    float eye_open_right;
    float eye_conf;
    float yaw_deg;          /* relative to the calibrated forward pose */
    float pitch_deg;
    float roll_deg;
    float gaze_yaw_deg;     /* combined head + iris gaze direction */
    float gaze_pitch_deg;
    float gaze_conf;
};

/* ---------------------------------------------------------------- vehicle */
enum lf_cmd_source {
    LF_SRC_DRIVER = 0,
    LF_SRC_VCTL = 1,
    LF_SRC_FALLBACK = 2,
};

enum lf_lamp_flags {
    LF_LAMP_HAZARDS = 1u << 0,
    LF_LAMP_BRAKE = 1u << 1,
};

struct lf_vehicle_state {
    uint64_t t_ns;          /* simulation step time (CLOCK_MONOTONIC) */
    uint64_t step;
    double x_m, y_m;        /* world position */
    double lat_deg, lon_deg; /* simulated GNSS */
    float heading_rad;      /* world frame, 0 = +x, counter-clockwise */
    float speed_mps;
    float accel_mps2;
    float steer_angle_rad;  /* road-wheel angle */
    float road_s_m;         /* distance along the road */
    float lane_offset_m;    /* + = left of the lane centre (simulated lane sensor) */
    float heading_err_rad;  /* vehicle heading minus road heading, + = pointing left (lane sensor) */
    float road_curvature;   /* 1/m at the vehicle */
    float lead_dist_m;      /* bumper to bumper; valid if lead_present */
    float lead_speed_mps;
    uint8_t lead_present;
    uint8_t lamps;          /* lf_lamp_flags */
    uint8_t doors_unlocked;
    uint8_t brake_hold;
    uint8_t cmd_source;     /* lf_cmd_source currently applied */
    uint8_t inputs_fresh;   /* driver inputs newer than 200 ms */
    uint16_t input_flags;   /* last valid lf_driver_inputs.flags */
    float in_steering, in_accelerator, in_brake;
    float set_speed_mps;    /* Assisted Mode set speed */
    uint32_t rejected_cmds; /* actuator commands rejected (credentials or range) */
    uint32_t rejected_inputs;
};

/* devctl DCMD_LF_ACTUATE payload (vctl, fallback_brake -> /dev/lifeline/vehicle). */
enum lf_act_flags {
    LF_ACT_HAZARDS = 1u << 0,
    LF_ACT_BRAKE_HOLD = 1u << 1,
    LF_ACT_DOORS_UNLOCK = 1u << 2,
    LF_ACT_TAKEOVER = 1u << 3,   /* fallback_brake: latch fallback as the command source */
    LF_ACT_RELEASE = 1u << 4,    /* vctl: hand control back to the driver */
    LF_ACT_ALL = 0x1Fu,
};

struct lf_actuate_cmd {
    uint16_t source;        /* lf_cmd_source (checked against the client's user ID) */
    uint16_t flags;         /* lf_act_flags */
    uint32_t seq;
    float steer_angle_rad;  /* road-wheel angle command */
    float accel_mps2;       /* + accelerate, - brake */
};

/* ---------------------------------------------------------------- vctl */
enum lf_vctl_phase {
    LF_PHASE_IDLE = 0,     /* driver drives */
    LF_PHASE_ASSIST,       /* lane centring + ACC */
    LF_PHASE_EF_ACTIVE,    /* emergency stop in progress (latched) */
    LF_PHASE_EF_STOPPED,   /* standstill, brake hold, hazards, doors unlocked */
};

enum lf_vctl_req {
    LF_REQ_NONE = 0,
    LF_REQ_EF_ENGAGE,
    LF_REQ_EF_CANCEL,      /* driver responded during the distinct warning phase (before EF) */
};

enum lf_vreq_flags {
    LF_VREQ_DRIVER_ATTENTIVE = 1u << 0, /* latest valid AI result: eyes open and gaze on the forward road */
};

struct lf_vctl_request {
    struct lf_msg_hdr hdr; /* LF_VCTL_REQUEST */
    uint16_t request;      /* lf_vctl_req */
    uint16_t reason;       /* lf_event_type that caused it */
    uint16_t sup_state;    /* lf_sup_state */
    uint16_t flags;        /* lf_vreq_flags */
};

struct lf_vctl_status {
    struct lf_msg_hdr hdr;  /* reply type LF_VCTL_REQUEST */
    uint16_t phase;         /* lf_vctl_phase */
    uint16_t ef_reason;
    uint64_t heartbeat;     /* +1 every cycle */
    uint64_t last_release_ns;
    uint64_t cycles;
    uint64_t deadline_misses;
    int64_t last_lateness_ns;
    int64_t max_lateness_ns;
    uint64_t ef_engaged_ns; /* 0 if never */
    uint64_t ef_stopped_ns;
    uint64_t last_request_ns; /* when the supervisor last sent a request */
    float last_steer_cmd_rad;
    float last_accel_cmd_mps2;
    int32_t pid;            /* vctl's pid and channel: fallback_brake attaches a connection (ConnectAttach, */
    int32_t chid;           /* no message, cannot block) and gets _PULSE_CODE_COIDDEATH when vctl dies */
    uint32_t actuate_errors; /* devctl failures or rejections */
    float ef_target_offset_m; /* EF lateral target (+ = left): 0 in lane, the shoulder centre otherwise */
    float ef_y_ref_m;         /* current lateral reference */
    uint16_t ef_mrm;          /* vctl_mrm: 0 in lane, 1 moving to the shoulder, 2 on the shoulder */
    uint16_t ef_region;       /* lf_region_id */
};

/* ---------------------------------------------------------------- supervisor */
enum lf_sup_state {
    LF_SUP_CALIBRATING = 0,
    LF_SUP_MONITORING,
    LF_SUP_DISTRACTION_WARNING,
    LF_SUP_DROWSINESS_WARNING,
    LF_SUP_SLEEP_WARNING,
    LF_SUP_UNRESPONSIVE,     /* distinct warning phase */
    LF_SUP_EMERGENCY_STOP,
    LF_SUP_STOPPED,
    LF_SUP_STATE_COUNT
};

enum lf_availability {
    LF_AVAIL_AVAILABLE = 0,
    LF_AVAIL_DEGRADED_HEAD_ONLY,
    LF_AVAIL_UNAVAILABLE,
};

enum lf_telltale {
    LF_TT_MONITORING_UNAVAILABLE = 1u << 0,
    LF_TT_DEGRADED = 1u << 1,
    LF_TT_EF_UNAVAILABLE = 1u << 2,
    LF_TT_EF_ACTIVE = 1u << 3,
    LF_TT_HAZARDS = 1u << 4,
};

enum lf_event_type {
    LF_EV_NONE = 0,
    LF_EV_STATE,            /* detail = new lf_sup_state */
    LF_EV_AVAILABILITY,     /* detail = new lf_availability */
    LF_EV_LONG_DISTRACTION,
    LF_EV_SHORT_DISTRACTIONS,
    LF_EV_MICROSLEEP,
    LF_EV_SLEEP,
    LF_EV_UNRESPONSIVE,
    LF_EV_DRIVER_RESPONSE,
    LF_EV_EF_REQUESTED,
    LF_EV_EF_ENGAGED,
    LF_EV_EF_TAKEOVER_BY_DRIVER,
    LF_EV_STANDSTILL,
    LF_EV_CALIBRATED,
    LF_EV_VCTL_LOST,
    LF_EV_VCTL_BACK,
    LF_EV_COUNT
};

struct lf_event {
    uint64_t t_ns;
    uint16_t type;          /* lf_event_type */
    uint16_t detail;
    uint32_t value;         /* event specific, e.g. duration in ms */
};

#define LF_SNAPSHOT_EVENTS 64u

struct lf_sup_snapshot {
    struct lf_msg_hdr hdr;  /* reply type LF_STATE_GET */
    uint16_t state;         /* lf_sup_state */
    uint16_t availability;  /* lf_availability */
    uint64_t now_ns;
    uint64_t state_since_ns;
    uint32_t telltales;     /* lf_telltale */
    uint32_t warning_level; /* 0 none, 1 distraction, 2 drowsiness, 3 urgent, 4 EF active */
    uint32_t off_road_ms;   /* running timers for the dashboard */
    uint32_t eyes_closed_ms;
    uint32_t vats_cumulative_ms;
    uint32_t phase_elapsed_ms;
    uint32_t calibration_left_ms;
    uint32_t results_received;
    struct lf_dsm_result last_result;
    struct lf_vctl_status vctl;
    float speed_mps;
    uint32_t event_count;   /* valid entries in events[], oldest first */
    struct lf_event events[LF_SNAPSHOT_EVENTS];
};

/* ---------------------------------------------------------------- size checks */
#ifdef __cplusplus
#define LF_STATIC_ASSERT(c, m) static_assert(c, m)
#else
#define LF_STATIC_ASSERT(c, m) _Static_assert(c, m)
#endif
LF_STATIC_ASSERT(sizeof(struct lf_frame_hdr) == 32, "lf_frame_hdr is a 32-byte wire format");
LF_STATIC_ASSERT(sizeof(struct lf_driver_inputs) == 32, "lf_driver_inputs is a 32-byte wire format");
LF_STATIC_ASSERT(sizeof(struct lf_msg_hdr) == 4, "lf_msg_hdr");
LF_STATIC_ASSERT(sizeof(struct lf_actuate_cmd) == 16, "lf_actuate_cmd");
LF_STATIC_ASSERT(sizeof(struct lf_vctl_request) == 12, "lf_vctl_request");
LF_STATIC_ASSERT(sizeof(struct lf_dsm_result) == 72, "lf_dsm_result layout changed");
LF_STATIC_ASSERT(sizeof(struct lf_event) == 16, "lf_event");
/* Replies are copied by the kernel in one MsgReply; keep them well under a few kB. */
LF_STATIC_ASSERT(sizeof(struct lf_sup_snapshot) < 2048, "lf_sup_snapshot too large");

#ifdef __cplusplus
}
#endif

#endif
