#include "lf_conf.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <sys/socket.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lf_log.h"

enum kind { K_INT, K_FLOAT, K_IPV4, K_REGION };

/* Road profiles. US: FHWA/AASHTO Interstate standard, 12 ft (3.66 m) lanes and a 10 ft (3.05 m) outside
 * shoulder. EU and UK: typical motorway values (DESIGN; national design rules vary). */
static const struct lf_region REGIONS[LF_REGION_COUNT] = {
    { "eu", "EU", 3.50f, 2.50f, -1 },
    { "us", "US", 3.66f, 3.05f, -1 },
    { "uk", "UK", 3.65f, 3.30f, +1 },
};

const struct lf_region *lf_region_get(int32_t id)
{
    return (id >= 0 && id < LF_REGION_COUNT) ? &REGIONS[id] : &REGIONS[LF_REGION_EU];
}

float lf_region_shoulder_offset_m(const struct lf_region *r)
{
    return (float)r->side * (0.5f * r->lane_w_m + 0.5f * r->shoulder_w_m);
}

struct key {
    const char *name;
    enum kind kind;
    size_t offset;
    double min, max;
};

#define I(f, lo, hi) { #f, K_INT, offsetof(struct lf_conf, f), lo, hi }
#define F(f, lo, hi) { #f, K_FLOAT, offsetof(struct lf_conf, f), lo, hi }

/* Ranges: wide enough for tuning, narrow enough to catch typos and unit mistakes. Limits that come from
 * Euro NCAP or EU ADDW are commented. */
static const struct key KEYS[] = {
    I(min_speed_kmh, 0, 200),
    I(calibration_ms, 5000, 120000),
    I(long_distraction_ms, 1000, 6000),
    I(vats_window_ms, 10000, 60000),
    I(vats_cumulative_ms, 1000, 30000),
    I(glance_tolerance_ms, 50, 500),          /* ADDW 3.3.2.4: at least 50 ms */
    I(microsleep_ms, 500, 3000),
    I(sleep_ms, 1000, 10000),
    I(unresponsive_after_warning_ms, 1000, 10000),
    I(unresponsive_eyes_closed_ms, 3000, 15000),
    I(distinct_warning_phase_ms, 1000, 5000), /* Requirement 4.8: reject above 5.0 s */
    I(distinct_warning_phase_max_ms, 1000, 5000), /* NCAP 1.4.3.3 */
    I(ai_stale_ms, 50, 2000),
    I(degraded_eye_conf_ms, 500, 10000),
    I(recover_valid_ms, 100, 10000),
    I(unavailable_inform_max_ms, 1000, 10000), /* NCAP: inform within 10 s */
    F(face_conf_min, 0.0, 1.0),
    F(eye_conf_min, 0.0, 1.0),
    F(gaze_conf_min, 0.0, 1.0),
    F(eye_closed_max, 0.05, 0.9),
    F(face_presence_min, 0.05, 0.99),
    I(iris_yaw_gain_deg, 10, 90),
    I(iris_pitch_gain_deg, 10, 90),
    I(zone_road_yaw_deg, 5, 45),
    I(zone_road_pitch_up_deg, 3, 45),
    I(zone_road_pitch_down_deg, 3, 45),
    I(zone_cluster_pitch_deg, 10, 80),
    I(zone_mirror_yaw_deg, 10, 90),
    I(control_period_ms, 5, 100),
    I(time_gap_min_ms, 500, 5000),
    I(ef_decel_max_mps2_x10, 5, 60),
    I(ef_decel_gap_max_mps2_x10, 10, 100),
    I(ef_lane_offset_max_cm, 10, 175),
    { "ef_region", K_REGION, offsetof(struct lf_conf, ef_region), 0, 0 },
    I(ef_shoulder, 0, 1),
    I(ef_shoulder_min_kmh, 30, 130),
    I(fallback_decel_mps2_x10, 5, 60),
    I(fallback_heartbeat_periods, 1, 10),
    I(uid_vctl, 1, 65535),       /* never root: Requirement 9.4 */
    I(uid_fallback, 1, 65535),
    F(sim_origin_lat_deg, -80.0, 80.0),
    F(sim_origin_lon_deg, -180.0, 180.0),
    I(sim_start_speed_kmh, 0, 130),
    { "psap_host", K_IPV4, offsetof(struct lf_conf, psap_host), 0, 0 },
    I(psap_port, 1, 65535),
    I(camera_port, 1, 65535),
    I(driver_input_port, 1, 65535),
    I(dashboard_port, 1, 65535),
    I(ecall_send_max_ms, 100, 10000),
    I(ecall_ack_timeout_ms, 100, 30000),
    I(event_summary_window_ms, 1000, 120000),
};
#define NKEYS (sizeof KEYS / sizeof KEYS[0])

static int fail(char *err, size_t errlen, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static int fail(char *err, size_t errlen, const char *fmt, ...)
{
    if (err && errlen) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, errlen, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = '\0';
    return s;
}

static int set_value(struct lf_conf *c, const struct key *k, const char *v, int line, char *err, size_t errlen)
{
    char *base = (char *)c + k->offset;
    if (k->kind == K_IPV4) {
        struct in_addr a;
        if (strlen(v) >= sizeof c->psap_host || inet_pton(AF_INET, v, &a) != 1)
            return fail(err, errlen, "line %d: %s: not a dotted IPv4 address: '%s'", line, k->name, v);
        strcpy(base, v);
        return 0;
    }
    if (k->kind == K_REGION) {
        for (int32_t i = 0; i < LF_REGION_COUNT; i++)
            if (strcmp(v, REGIONS[i].key) == 0) {
                memcpy(base, &i, sizeof i);
                return 0;
            }
        return fail(err, errlen, "line %d: %s: unknown region '%s' (eu, us, uk)", line, k->name, v);
    }
    char *end;
    errno = 0;
    if (k->kind == K_INT) {
        long n = strtol(v, &end, 10);
        if (errno || end == v || *end != '\0')
            return fail(err, errlen, "line %d: %s: not an integer: '%s'", line, k->name, v);
        if ((double)n < k->min || (double)n > k->max)
            return fail(err, errlen, "line %d: %s = %ld is out of range %.0f..%.0f", line, k->name, n, k->min,
                        k->max);
        int32_t i = (int32_t)n;
        memcpy(base, &i, sizeof i);
    } else {
        double d = strtod(v, &end);
        if (errno || end == v || *end != '\0' || d != d)
            return fail(err, errlen, "line %d: %s: not a number: '%s'", line, k->name, v);
        if (d < k->min || d > k->max)
            return fail(err, errlen, "line %d: %s = %g is out of range %g..%g", line, k->name, d, k->min, k->max);
        float f = (float)d;
        memcpy(base, &f, sizeof f);
    }
    return 0;
}

/* Rules that involve more than one key. */
static int cross_check(const struct lf_conf *c, char *err, size_t errlen)
{
    if (c->vats_cumulative_ms >= c->vats_window_ms)
        return fail(err, errlen, "vats_cumulative_ms (%d) must be below vats_window_ms (%d)", c->vats_cumulative_ms,
                    c->vats_window_ms);
    if (c->microsleep_ms >= c->sleep_ms)
        return fail(err, errlen, "microsleep_ms (%d) must be below sleep_ms (%d)", c->microsleep_ms, c->sleep_ms);
    if (c->unresponsive_eyes_closed_ms <= c->sleep_ms)
        return fail(err, errlen, "unresponsive_eyes_closed_ms (%d) must be above sleep_ms (%d)",
                    c->unresponsive_eyes_closed_ms, c->sleep_ms);
    if (c->distinct_warning_phase_ms > c->distinct_warning_phase_max_ms)
        return fail(err, errlen, "distinct_warning_phase_ms (%d) exceeds distinct_warning_phase_max_ms (%d)",
                    c->distinct_warning_phase_ms, c->distinct_warning_phase_max_ms);
    if (c->ef_decel_gap_max_mps2_x10 < c->ef_decel_max_mps2_x10)
        return fail(err, errlen, "ef_decel_gap_max_mps2_x10 (%d) must be at least ef_decel_max_mps2_x10 (%d)",
                    c->ef_decel_gap_max_mps2_x10, c->ef_decel_max_mps2_x10);
    if (c->zone_mirror_yaw_deg <= c->zone_road_yaw_deg)
        return fail(err, errlen, "zone_mirror_yaw_deg (%d) must be above zone_road_yaw_deg (%d)",
                    c->zone_mirror_yaw_deg, c->zone_road_yaw_deg);
    if (c->zone_cluster_pitch_deg <= c->zone_road_pitch_down_deg)
        return fail(err, errlen, "zone_cluster_pitch_deg (%d) must be above zone_road_pitch_down_deg (%d)",
                    c->zone_cluster_pitch_deg, c->zone_road_pitch_down_deg);
    if (c->ai_stale_ms <= c->control_period_ms)
        return fail(err, errlen, "ai_stale_ms (%d) must be above control_period_ms (%d)", c->ai_stale_ms,
                    c->control_period_ms);
    return 0;
}

int lf_conf_parse(const char *text, struct lf_conf *c, char *err, size_t errlen)
{
    unsigned char seen[NKEYS];
    memset(seen, 0, sizeof seen);
    memset(c, 0, sizeof *c);
    if (err && errlen) err[0] = '\0';
    int line = 0;
    const char *p = text;
    while (*p) {
        line++;
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char buf[256];
        if (len >= sizeof buf) return fail(err, errlen, "line %d: longer than %zu characters", line, sizeof buf - 1);
        memcpy(buf, p, len);
        buf[len] = '\0';
        p += len + (nl ? 1 : 0);

        char *hash = strchr(buf, '#');
        if (hash) *hash = '\0';
        char *s = trim(buf);
        if (*s == '\0') continue;
        char *eq = strchr(s, '=');
        if (!eq) return fail(err, errlen, "line %d: expected 'key = value'", line);
        *eq = '\0';
        char *k = trim(s), *v = trim(eq + 1);
        if (*v == '\0') return fail(err, errlen, "line %d: %s: missing value", line, k);
        size_t i = 0;
        while (i < NKEYS && strcmp(KEYS[i].name, k) != 0) i++;
        if (i == NKEYS) return fail(err, errlen, "line %d: unknown key '%s'", line, k);
        if (seen[i]) return fail(err, errlen, "line %d: %s given twice", line, k);
        seen[i] = 1;
        if (set_value(c, &KEYS[i], v, line, err, errlen) != 0) return -1;
    }
    for (size_t i = 0; i < NKEYS; i++)
        if (!seen[i]) return fail(err, errlen, "missing key '%s'", KEYS[i].name);
    return cross_check(c, err, errlen);
}

int lf_conf_load(const char *path, struct lf_conf *c, char *err, size_t errlen)
{
    static char text[65536]; /* static: no heap, and too big for a small thread stack */
    FILE *f = fopen(path, "rb");
    if (!f) return fail(err, errlen, "%s: %s", path, strerror(errno));
    size_t n = fread(text, 1, sizeof text, f);
    int bad = ferror(f);
    fclose(f);
    if (bad) return fail(err, errlen, "%s: read error", path);
    if (n == sizeof text) return fail(err, errlen, "%s: larger than %zu bytes", path, sizeof text - 1);
    text[n] = '\0';
    if (memchr(text, '\0', n)) return fail(err, errlen, "%s: contains a NUL byte", path);
    if (lf_conf_parse(text, c, err, errlen) != 0) {
        /* prefix the file name */
        char tmp[256];
        snprintf(tmp, sizeof tmp, "%s", err ? err : "");
        return fail(err, errlen, "%s: %s", path, tmp);
    }
    return 0;
}

const char *lf_conf_default_path(void)
{
    const char *e = getenv("LF_CONF");
    return (e && *e) ? e : "/data/lifeline/config/lifeline.conf";
}

void lf_conf_log(const struct lf_conf *c)
{
    for (size_t i = 0; i < NKEYS; i++) {
        const char *base = (const char *)c + KEYS[i].offset;
        if (KEYS[i].kind == K_INT) {
            int32_t v;
            memcpy(&v, base, sizeof v);
            LF_INFO("conf %s = %d", KEYS[i].name, v);
        } else if (KEYS[i].kind == K_FLOAT) {
            float v;
            memcpy(&v, base, sizeof v);
            LF_INFO("conf %s = %.3f", KEYS[i].name, (double)v);
        } else if (KEYS[i].kind == K_REGION) {
            int32_t v;
            memcpy(&v, base, sizeof v);
            LF_INFO("conf %s = %s", KEYS[i].name, lf_region_get(v)->key);
        } else {
            LF_INFO("conf %s = %s", KEYS[i].name, base);
        }
    }
}
