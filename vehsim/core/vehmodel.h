/* Simulated vehicle and road (Requirement 11). Pure C, no QNX calls: used by vehsim and linked into the vctl
 * unit tests (Task 7.2).
 *
 * Road: centre line of the ego lane made of straight and constant-curvature segments, 3.5 m lanes.
 * Vehicle: kinematic bicycle model (wheelbase 2.8 m) with first-order actuator lag, stepped every 10 ms.
 * Lead vehicle: same lane, scripted speed profile over time.
 * Frames: world x/y in metres, heading counter-clockwise from +x; lane offset + = left of the centre line.
 */
#ifndef LF_VEHMODEL_H
#define LF_VEHMODEL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VM_WHEELBASE_M 2.8f
#define VM_LANE_WIDTH_M 3.5f
#define VM_STEER_MAX_RAD 0.5f       /* road-wheel angle limit */
#define VM_ACCEL_MAX 3.0f           /* m/s^2 */
#define VM_DECEL_MAX 9.0f           /* m/s^2, physical braking limit */
#define VM_STEER_TAU_S 0.10f        /* actuator lag time constants */
#define VM_ACCEL_TAU_S 0.20f
#define VM_COAST_DECEL 0.4f         /* no pedal: rolling resistance and drag */
#define VM_DRIVER_STEER_RAD 0.08f   /* road-wheel angle at full keyboard steering input */
#define VM_MAX_SEGMENTS 16
#define VM_MAX_PROFILE 16

struct vm_segment {
    float length_m;
    float curvature; /* 1/m, + = left turn */
};

struct vm_road {
    int n;
    struct vm_segment seg[VM_MAX_SEGMENTS];
    /* start pose of each segment (computed by vm_road_init) */
    double sx[VM_MAX_SEGMENTS], sy[VM_MAX_SEGMENTS], spsi[VM_MAX_SEGMENTS], ss[VM_MAX_SEGMENTS];
    double total_m;
};

/* The demo road: straights and gentle curves (radius 600-1000 m, comfortable at 90-130 km/h), 12 km. */
void vm_road_demo(struct vm_road *r);
/* Straight road only (tests). */
void vm_road_straight(struct vm_road *r, float length_m);
void vm_road_init(struct vm_road *r);

/* Centre-line pose at distance s (beyond the end the last segment continues). */
void vm_road_pose(const struct vm_road *r, double s, double *x, double *y, double *psi, float *curvature);

/* Project a point onto the centre line near s_guess: returns s, and the signed lateral offset (+ left). */
double vm_road_project(const struct vm_road *r, double x, double y, double s_guess, float *offset);

struct vm_profile_pt {
    float t_s;     /* time since start */
    float v_mps;   /* lead speed from this time on (linear ramp from the previous point) */
};

struct vm_lead {
    int present;
    double s;      /* distance along the road of the lead's rear bumper */
    float v;
    int n;
    struct vm_profile_pt p[VM_MAX_PROFILE];
};

struct vm_vehicle {
    double x, y, psi;
    float v, a;           /* speed (>= 0) and actual longitudinal acceleration */
    float delta;          /* actual road-wheel angle */
    double s;             /* road position (projection) */
    float offset;         /* lane offset */
    float heading_err;    /* psi minus road heading at s, wrapped to [-pi, pi] */
    float curvature;      /* road curvature at s */
};

struct vm_cmd {
    float steer_rad;      /* road-wheel angle command */
    float accel_mps2;     /* + accelerate, - brake; clamped to [-VM_DECEL_MAX, VM_ACCEL_MAX] */
    int brake_hold;       /* at standstill: hold (no creep) */
};

struct vm_world {
    struct vm_road road;
    struct vm_vehicle ego;
    struct vm_lead lead;
    double t_s;
};

/* Ego at the start of the road, centred in the lane, at speed v0; lead `gap_m` ahead (gap <= 0: no lead). */
void vm_world_init(struct vm_world *w, float v0_mps, float gap_m, float lead_v_mps);
void vm_lead_profile(struct vm_world *w, const struct vm_profile_pt *p, int n);

/* Advance by dt seconds with command c. */
void vm_step(struct vm_world *w, const struct vm_cmd *c, float dt);

/* Driver inputs (steering -1..1, pedals 0..1) to a vehicle command. */
struct vm_cmd vm_driver_cmd(float steering, float accelerator, float brake, float v);

/* Bumper-to-bumper gap to the lead (vehicle length 4.7 m); large if there is no lead. */
float vm_lead_gap(const struct vm_world *w);

/* Flat-earth GNSS: origin plus local x (east) / y (north). */
void vm_gnss(double lat0, double lon0, double x, double y, double *lat, double *lon);

#ifdef __cplusplus
}
#endif

#endif
