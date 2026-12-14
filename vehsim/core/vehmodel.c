#include "vehmodel.h"

#include <math.h>
#include <string.h>

#define VM_CAR_LENGTH_M 4.7f
#define PI 3.14159265358979323846

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

void vm_road_init(struct vm_road *r)
{
    double x = 0, y = 0, psi = 0, s = 0;
    for (int i = 0; i < r->n; i++) {
        r->sx[i] = x;
        r->sy[i] = y;
        r->spsi[i] = psi;
        r->ss[i] = s;
        const double L = r->seg[i].length_m, k = r->seg[i].curvature;
        if (fabs(k) < 1e-9) {
            x += L * cos(psi);
            y += L * sin(psi);
        } else {
            x += (sin(psi + k * L) - sin(psi)) / k;
            y += (cos(psi) - cos(psi + k * L)) / k;
            psi += k * L;
        }
        s += L;
    }
    r->total_m = s;
}

void vm_road_demo(struct vm_road *r)
{
    static const struct vm_segment demo[] = {
        { 1500, 0 },          { 600, 1.0f / 800 },  { 1200, 0 },        { 500, -1.0f / 600 },
        { 2000, 0 },          { 800, 1.0f / 1000 }, { 1500, 0 },        { 600, -1.0f / 700 },
        { 3300, 0 },
    };
    memset(r, 0, sizeof *r);
    r->n = (int)(sizeof demo / sizeof demo[0]);
    memcpy(r->seg, demo, sizeof demo);
    vm_road_init(r);
}

void vm_road_straight(struct vm_road *r, float length_m)
{
    memset(r, 0, sizeof *r);
    r->n = 1;
    r->seg[0].length_m = length_m;
    vm_road_init(r);
}

static int seg_at(const struct vm_road *r, double s)
{
    int i = r->n - 1;
    while (i > 0 && s < r->ss[i]) i--;
    return i;
}

void vm_road_pose(const struct vm_road *r, double s, double *x, double *y, double *psi, float *curvature)
{
    if (s < 0) s = 0;
    const int i = seg_at(r, s);
    const double d = s - r->ss[i], k = r->seg[i].curvature, p0 = r->spsi[i];
    if (fabs(k) < 1e-9) {
        *x = r->sx[i] + d * cos(p0);
        *y = r->sy[i] + d * sin(p0);
        *psi = p0;
    } else {
        *x = r->sx[i] + (sin(p0 + k * d) - sin(p0)) / k;
        *y = r->sy[i] + (cos(p0) - cos(p0 + k * d)) / k;
        *psi = p0 + k * d;
    }
    if (curvature) *curvature = (float)k;
}

double vm_road_project(const struct vm_road *r, double x, double y, double s_guess, float *offset)
{
    double s = s_guess, cx, cy, psi;
    for (int it = 0; it < 4; it++) { /* Newton on the tangent: converges in 1-2 steps for small offsets */
        vm_road_pose(r, s, &cx, &cy, &psi, NULL);
        const double ds = (x - cx) * cos(psi) + (y - cy) * sin(psi);
        s += ds;
        if (s < 0) s = 0;
        if (fabs(ds) < 1e-6) break;
    }
    vm_road_pose(r, s, &cx, &cy, &psi, NULL);
    if (offset) *offset = (float)(-(x - cx) * sin(psi) + (y - cy) * cos(psi));
    return s;
}

void vm_world_init(struct vm_world *w, float v0_mps, float gap_m, float lead_v_mps)
{
    struct vm_road road = w->road; /* keep a road set by the caller */
    memset(w, 0, sizeof *w);
    w->road = road.n ? road : w->road;
    if (!w->road.n) vm_road_demo(&w->road);
    w->ego.s = 50.0;
    vm_road_pose(&w->road, w->ego.s, &w->ego.x, &w->ego.y, &w->ego.psi, &w->ego.curvature);
    w->ego.v = v0_mps;
    if (gap_m > 0) {
        w->lead.present = 1;
        w->lead.s = w->ego.s + gap_m + VM_CAR_LENGTH_M;
        w->lead.v = lead_v_mps;
        w->lead.n = 1;
        w->lead.p[0].t_s = 0;
        w->lead.p[0].v_mps = lead_v_mps;
    }
}

void vm_lead_profile(struct vm_world *w, const struct vm_profile_pt *p, int n)
{
    if (n > VM_MAX_PROFILE) n = VM_MAX_PROFILE;
    w->lead.n = n;
    memcpy(w->lead.p, p, (size_t)n * sizeof *p);
}

static float lead_speed_at(const struct vm_lead *l, double t)
{
    if (l->n == 0) return l->v;
    if (t <= l->p[0].t_s) return l->p[0].v_mps;
    for (int i = 1; i < l->n; i++) {
        if (t < l->p[i].t_s) {
            const double f = (t - l->p[i - 1].t_s) / (l->p[i].t_s - l->p[i - 1].t_s);
            return (float)(l->p[i - 1].v_mps + f * (l->p[i].v_mps - l->p[i - 1].v_mps));
        }
    }
    return l->p[l->n - 1].v_mps;
}

void vm_step(struct vm_world *w, const struct vm_cmd *c, float dt)
{
    struct vm_vehicle *e = &w->ego;
    const float steer_cmd = clampf(c->steer_rad, -VM_STEER_MAX_RAD, VM_STEER_MAX_RAD);
    float acc_cmd = clampf(c->accel_mps2, -VM_DECEL_MAX, VM_ACCEL_MAX);
    e->delta += (steer_cmd - e->delta) * clampf(dt / VM_STEER_TAU_S, 0, 1);
    e->a += (acc_cmd - e->a) * clampf(dt / VM_ACCEL_TAU_S, 0, 1);

    /* No reverse: braking or coasting at standstill keeps v = 0; brake hold prevents creeping off. */
    float v_new = e->v + e->a * dt;
    if (v_new < 0 || (c->brake_hold && e->v < 0.05f && acc_cmd <= 0)) v_new = 0;
    const float v_mid = 0.5f * (e->v + v_new);
    e->x += v_mid * dt * cos(e->psi);
    e->y += v_mid * dt * sin(e->psi);
    e->psi += v_mid / VM_WHEELBASE_M * tanf(e->delta) * dt;
    if (e->psi > PI) e->psi -= 2 * PI;
    if (e->psi < -PI) e->psi += 2 * PI;
    if (v_new == 0 && e->a < 0) e->a = 0;
    e->v = v_new;
    e->s = vm_road_project(&w->road, e->x, e->y, e->s, &e->offset);
    double px, py, ppsi;
    vm_road_pose(&w->road, e->s, &px, &py, &ppsi, &e->curvature);
    double he = e->psi - ppsi;
    while (he > PI) he -= 2 * PI;
    while (he < -PI) he += 2 * PI;
    e->heading_err = (float)he;

    w->t_s += dt;
    if (w->lead.present) {
        w->lead.v = lead_speed_at(&w->lead, w->t_s);
        w->lead.s += w->lead.v * dt;
    }
}

struct vm_cmd vm_driver_cmd(float steering, float accelerator, float brake, float v)
{
    struct vm_cmd c;
    c.steer_rad = clampf(steering, -1, 1) * VM_DRIVER_STEER_RAD;
    const float acc = clampf(accelerator, 0, 1) * VM_ACCEL_MAX, br = clampf(brake, 0, 1) * VM_DECEL_MAX;
    c.accel_mps2 = br > 0.01f ? -br : (acc > 0.01f ? acc : (v > 0 ? -VM_COAST_DECEL : 0));
    c.brake_hold = 0;
    return c;
}

float vm_lead_gap(const struct vm_world *w)
{
    if (!w->lead.present) return 1e6f;
    return (float)(w->lead.s - w->ego.s - VM_CAR_LENGTH_M);
}

void vm_gnss(double lat0, double lon0, double x, double y, double *lat, double *lon)
{
    const double m_per_deg = 111320.0;
    *lat = lat0 + y / m_per_deg;
    *lon = lon0 + x / (m_per_deg * cos(lat0 * PI / 180.0));
}
