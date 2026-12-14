/* bridge: dashboard server. Read-only toward the vehicle and the supervisor (Requirement 6.3): it maps the
 * shared-memory regions read-only, asks the supervisor for snapshots (LF_STATE_GET) and has no path to send
 * actuator commands or change supervisor state. Incoming WebSocket data is read and discarded.
 *
 * FIFO 10, one thread, select(): HTTP static files from <web_dir>, a WebSocket at /ws that receives one
 * JSON snapshot every 100 ms, and /frame.jpg with the newest camera frame (live preview).
 * Usage: bridge [-c conf] [-w web_dir] [-P prio]
 */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <sched.h>
#include <signal.h>
#include <netinet/tcp.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/utsname.h>
#include <unistd.h>

#include "../supervisor/core/sup_core.h" /* state and event names */
#include "lf_conf.h"
#include "lf_ipc.h"
#include "lf_log.h"
#include "lf_ring.h"
#include "lf_shm.h"
#include "lf_time.h"
#include "ws.h"

#define MAX_CLIENTS 8
#define PUSH_NS (100 * LF_NS_PER_MS)

struct client {
    int fd;
    int ws;          /* 1 after the WebSocket handshake */
    size_t have;
    char req[2048];
};

static struct lf_conf g_conf;
static const char *g_web = "/data/lifeline/web";
static struct client g_cl[MAX_CLIENTS];
static const void *g_frames; /* camera frame ring, mapped read-only (NULL until camrx has created it) */

/* Identity regions written by each process at start (lf_proc_announce), mapped read-only. */
static const char *const g_proc_names[] = { "vehsim", "fallback_brake", "vctl", "supervisor", "ecall",
                                            "camrx", "dsm_ai", "bridge" };
#define N_PROCS (sizeof g_proc_names / sizeof g_proc_names[0])
static const void *g_procs[N_PROCS];

static const char *policy_name(int p)
{
    switch (p) {
    case SCHED_FIFO: return "FIFO";
    case SCHED_RR: return "RR";
    case SCHED_SPORADIC: return "SPORADIC";
    default: return "OTHER";
    }
}

static const char *mime(const char *path)
{
    const char *dot = strrchr(path, '.');
    if (!dot) return "application/octet-stream";
    if (!strcmp(dot, ".html")) return "text/html; charset=utf-8";
    if (!strcmp(dot, ".js")) return "text/javascript; charset=utf-8";
    if (!strcmp(dot, ".css")) return "text/css; charset=utf-8";
    if (!strcmp(dot, ".svg")) return "image/svg+xml";
    if (!strcmp(dot, ".png")) return "image/png";
    return "application/octet-stream";
}

static void drop(struct client *c)
{
    if (c->fd >= 0) close(c->fd);
    c->fd = -1;
    c->ws = 0;
    c->have = 0;
}

static int send_all(int fd, const void *buf, size_t n)
{
    const char *p = buf;
    while (n) {
        ssize_t r = send(fd, p, n, 0);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            return -1;
        }
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

static void http_error(struct client *c, int code, const char *text)
{
    char buf[256];
    int n = snprintf(buf, sizeof buf, "HTTP/1.1 %d %s\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", code, text);
    send_all(c->fd, buf, (size_t)n);
    drop(c);
}

static void serve_file(struct client *c, const char *path)
{
    /* Only [A-Za-z0-9._-/] and no "..": files below the web directory only. */
    for (const char *p = path; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '.' ||
              *p == '_' || *p == '-' || *p == '/')) {
            http_error(c, 400, "Bad Request");
            return;
        }
    if (strstr(path, "..")) {
        http_error(c, 400, "Bad Request");
        return;
    }
    char full[512];
    snprintf(full, sizeof full, "%s%s", g_web, strcmp(path, "/") ? path : "/index.html");
    FILE *f = fopen(full, "rb");
    if (!f) {
        http_error(c, 404, "Not Found");
        return;
    }
    static char body[262144];
    size_t n = fread(body, 1, sizeof body, f);
    fclose(f);
    char hdr[256];
    int hn = snprintf(hdr, sizeof hdr,
                      "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-cache\r\n"
                      "Connection: close\r\n\r\n",
                      mime(full), n);
    if (send_all(c->fd, hdr, (size_t)hn) == 0) send_all(c->fd, body, n);
    drop(c);
}

/* GET /frame.jpg: the newest camera frame as it arrived from camsend (JPEG), for the dashboard's live preview.
 * Read from the frame ring with the same read-only, lock-free reader dsm_ai uses; nothing is written. */
static void serve_frame(struct client *c)
{
    static uint8_t jpg[512 * 1024]; /* 640x480 JPEG at quality 85 is about 40-60 kB */
    struct lf_frame_meta m;
    uint64_t last = 0; /* always take the newest frame */
    if (!g_frames || !lf_ring_connected(g_frames) || lf_ring_read_latest(g_frames, &last, &m, jpg, sizeof jpg) != 1 ||
        m.format != LF_FMT_JPEG) {
        http_error(c, 503, "Service Unavailable"); /* no camera, or RGB24 frames (preview needs JPEG) */
        return;
    }
    char hdr[256];
    int hn = snprintf(hdr, sizeof hdr,
                      "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\nCache-Control: no-store\r\n"
                      "X-Frame-Seq: %u\r\nConnection: close\r\n\r\n",
                      m.len, m.frame_seq);
    /* A 50 ms send timeout per client (set at accept) bounds the time a slow browser can hold this thread. */
    if (send_all(c->fd, hdr, (size_t)hn) == 0) send_all(c->fd, jpg, m.len);
    drop(c);
}

static void handle_request(struct client *c)
{
    char *end = strstr(c->req, "\r\n\r\n");
    if (!end) {
        if (c->have >= sizeof c->req - 1) http_error(c, 431, "Request Header Fields Too Large");
        return;
    }
    char method[8], path[256];
    if (sscanf(c->req, "%7s %255s", method, path) != 2 || strcmp(method, "GET") != 0) {
        http_error(c, 405, "Method Not Allowed");
        return;
    }
    if (!strcmp(path, "/ws")) {
        const char *k = strstr(c->req, "Sec-WebSocket-Key:");
        if (!k) {
            http_error(c, 400, "Bad Request");
            return;
        }
        k += strlen("Sec-WebSocket-Key:");
        while (*k == ' ') k++;
        char key[64];
        size_t i = 0;
        while (k[i] && k[i] != '\r' && i < sizeof key - 1) {
            key[i] = k[i];
            i++;
        }
        key[i] = '\0';
        char acc[29];
        lf_ws_accept(key, acc);
        char resp[256];
        int n = snprintf(resp, sizeof resp,
                         "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                         "Sec-WebSocket-Accept: %s\r\n\r\n",
                         acc);
        if (send_all(c->fd, resp, (size_t)n) != 0) {
            drop(c);
            return;
        }
        c->ws = 1;
        c->have = 0;
        return;
    }
    if (!strncmp(path, "/frame.jpg", 10) && (path[10] == '\0' || path[10] == '?')) { /* ?n= defeats caching */
        serve_frame(c);
        return;
    }
    serve_file(c, path);
}

/* ---------------------------------------------------------------- snapshot */
static size_t build_json(char *o, size_t cap, int sup_coid, const void *vp, const void *cp, const void *fp)
{
    static struct lf_sup_snapshot s;
    int have_sup = 0;
    uint64_t rtt_ns = 0;
    if (sup_coid != -1) {
        struct lf_msg_hdr q = { LF_STATE_GET, LF_MSG_VERSION };
        struct sigevent ub;
        SIGEV_UNBLOCK_INIT(&ub);
        uint64_t to = 20 * LF_NS_PER_MS;
        const uint64_t t0 = lf_now_ns();
        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, &ub, &to, NULL);
        have_sup = MsgSend(sup_coid, &q, sizeof q, &s, sizeof s) != -1;
        rtt_ns = lf_now_ns() - t0; /* send, supervisor runs at its priority, reply copied by the kernel */
    }
    struct lf_vehicle_state v;
    memset(&v, 0, sizeof v);
    int have_v = vp && lf_seq_read(&((const struct lf_shm_vehicle *)vp)->lock, &v,
                                   &((const struct lf_shm_vehicle *)vp)->st, sizeof v, 8) == 0;
    struct lf_vctl_status vc;
    memset(&vc, 0, sizeof vc);
    int have_c = cp && lf_seq_read(&((const struct lf_shm_vctl *)cp)->lock, &vc, &((const struct lf_shm_vctl *)cp)->st,
                                   sizeof vc, 8) == 0;
    const uint64_t now = lf_now_ns();
    const struct lf_conf *k = &g_conf;
    size_t n = (size_t)snprintf(o, cap, "{\"t_ms\":%llu,\"sup\":%s", (unsigned long long)(now / LF_NS_PER_MS),
                                have_sup ? "true" : "false");
#define ADD(...) do { if (n < cap) n += (size_t)snprintf(o + n, cap - n, __VA_ARGS__); } while (0)
    ADD(",\"ipc\":{\"rtt_us\":%.1f,\"bytes\":%zu}", rtt_ns / 1000.0, sizeof s);
    static struct utsname un;
    if (!un.sysname[0]) uname(&un);
    ADD(",\"os\":\"%s %s %s\"", un.sysname, un.release, un.machine);
    /* Processes: identity from their own regions; liveness with kill(pid, 0) (EPERM = exists under another
     * user ID, ESRCH = gone). */
    ADD(",\"procs\":[");
    for (unsigned i = 0; i < N_PROCS; i++) {
        struct lf_proc_info pi;
        const struct lf_shm_proc *r = g_procs[i];
        if (!r || lf_seq_read(&r->lock, &pi, &r->st, sizeof pi, 8) != 0) {
            ADD("%s{\"n\":\"%s\",\"pid\":0}", i ? "," : "", g_proc_names[i]);
            continue;
        }
        const int alive = pi.pid > 0 && (kill(pi.pid, 0) == 0 || errno == EPERM);
        ADD("%s{\"n\":\"%s\",\"pid\":%d,\"uid\":%u,\"pol\":\"%s\",\"prio\":%d,\"low\":%d,\"bud_ms\":%.0f,"
            "\"per_ms\":%.0f,\"up_s\":%.1f,\"alive\":%d}",
            i ? "," : "", g_proc_names[i], pi.pid, pi.uid, policy_name(pi.policy), pi.prio, pi.low_prio,
            pi.budget_us / 1000.0, pi.period_us / 1000.0, (double)(now - pi.start_ns) / 1e9, alive);
    }
    ADD("]");
    if (have_sup) {
        const struct lf_dsm_result *r = &s.last_result;
        ADD(",\"state\":\"%s\",\"avail\":%u,\"warn\":%u,\"tt\":%u,\"results\":%u", sup_state_name(s.state),
            s.availability, s.warning_level, s.telltales, s.results_received);
        ADD(",\"timers\":{\"off_road\":%u,\"off_road_limit\":%d,\"vats\":%u,\"vats_limit\":%d,\"eyes_closed\":%u,"
            "\"microsleep\":%d,\"sleep\":%d,\"unresp_eyes\":%d,\"phase\":%u,\"phase_limit\":%d}",
            s.off_road_ms, k->long_distraction_ms, s.vats_cumulative_ms, k->vats_cumulative_ms, s.eyes_closed_ms,
            k->microsleep_ms, k->sleep_ms, k->unresponsive_eyes_closed_ms, s.phase_elapsed_ms,
            k->distinct_warning_phase_ms);
        ADD(",\"ai\":{\"face\":%u,\"face_conf\":%.2f,\"eye_l\":%.2f,\"eye_r\":%.2f,\"eye_conf\":%.2f,\"yaw\":%.1f,"
            "\"pitch\":%.1f,\"roll\":%.1f,\"gaze_yaw\":%.1f,\"gaze_pitch\":%.1f,\"zone\":%u,\"gaze_conf\":%.2f,"
            "\"calibrating\":%u,\"proc_ms\":%.1f,\"age_ms\":%.0f}",
            r->face_present, r->face_conf, r->eye_open_left, r->eye_open_right, r->eye_conf, r->yaw_deg, r->pitch_deg,
            r->roll_deg, r->gaze_yaw_deg, r->gaze_pitch_deg, r->gaze_zone, r->gaze_conf, r->calibrating,
            r->processing_us / 1000.0,
            r->frame_arrival_ns && s.now_ns > r->frame_arrival_ns ? (double)(s.now_ns - r->frame_arrival_ns) / 1e6 : -1.0);
        ADD(",\"events\":[");
        const uint32_t first = s.event_count > 12 ? s.event_count - 12 : 0;
        for (uint32_t i = first; i < s.event_count; i++) {
            const struct lf_event *e = &s.events[i];
            ADD("%s{\"t_s\":%.1f,\"name\":\"%s\",\"value\":%u,\"detail\":%u}", i > first ? "," : "",
                -(double)(s.now_ns - e->t_ns) / 1e9, e->type == LF_EV_STATE ? sup_state_name(e->detail) : sup_event_name(e->type),
                e->value, e->detail);
        }
        ADD("]");
    }
    if (have_v)
        ADD(",\"veh\":{\"speed_kmh\":%.1f,\"set_kmh\":%.0f,\"offset\":%.2f,\"heading_err\":%.4f,\"curv\":%.5f,"
            "\"road_s\":%.1f,\"lead\":%u,\"lead_gap\":%.1f,\"lead_kmh\":%.1f,\"hazards\":%u,\"brake\":%u,"
            "\"doors\":%u,\"brake_hold\":%u,\"source\":%u,\"steer\":%.3f,\"assist\":%u,\"lat\":%.6f,\"lon\":%.6f,"
            "\"rejected\":%u,\"step\":%llu,\"age_ms\":%.0f}",
            v.speed_mps * 3.6, v.set_speed_mps * 3.6, v.lane_offset_m, v.heading_err_rad, v.road_curvature, v.road_s_m,
            v.lead_present, v.lead_dist_m, v.lead_speed_mps * 3.6, (v.lamps & LF_LAMP_HAZARDS) ? 1u : 0u,
            (v.lamps & LF_LAMP_BRAKE) ? 1u : 0u, v.doors_unlocked, v.brake_hold, v.cmd_source, v.steer_angle_rad,
            (v.input_flags & LF_IN_ASSIST_ON) ? 1u : 0u, v.lat_deg, v.lon_deg, v.rejected_cmds,
            (unsigned long long)v.step, v.t_ns && now > v.t_ns ? (double)(now - v.t_ns) / 1e6 : 0.0);
    {   /* road profile of the configured region (dashboard drawing and labels) */
        const struct lf_region *rg = lf_region_get(k->ef_region);
        ADD(",\"road\":{\"region\":\"%s\",\"lane_w\":%.2f,\"sh_w\":%.2f,\"side\":%d,\"shoulder\":%d}", rg->label,
            rg->lane_w_m, rg->shoulder_w_m, rg->side, k->ef_shoulder);
    }
    if (have_c) {
        const struct lf_shm_vctl *c = cp;
        /* p50 / p99 from the histogram (0.1 ms bins). */
        uint64_t total = atomic_load(&((struct lf_shm_vctl *)c)->hist_total), acc = 0;
        int p50 = -1, p99 = -1;
        for (unsigned i = 0; i < LF_LAT_BINS && total; i++) {
            acc += atomic_load(&((struct lf_shm_vctl *)c)->hist[i]);
            if (p50 < 0 && acc * 2 >= total) p50 = (int)i;
            if (p99 < 0 && acc * 100 >= total * 99) p99 = (int)i;
        }
        ADD(",\"vctl\":{\"mrm\":%u,\"tgt\":%.2f,\"yref\":%.2f,", vc.ef_mrm, vc.ef_target_offset_m, vc.ef_y_ref_m);
        ADD("\"phase\":%u,\"cycles\":%llu,\"misses\":%llu,\"last_us\":%lld,\"max_us\":%lld,\"p50_us\":%d,"
            "\"p99_us\":%d,\"age_ms\":%.0f,\"pid\":%d,\"chid\":%d,\"req_age_ms\":%.0f,\"act_err\":%u,"
            "\"recent\":[",
            vc.phase, (unsigned long long)vc.cycles, (unsigned long long)vc.deadline_misses,
            (long long)(vc.last_lateness_ns / 1000), (long long)(vc.max_lateness_ns / 1000),
            p50 < 0 ? -1 : (p50 * 100 + 50), p99 < 0 ? -1 : (p99 * 100 + 50),
            vc.last_release_ns ? (double)(now - vc.last_release_ns) / 1e6 : -1.0, vc.pid, vc.chid,
            vc.last_request_ns && now > vc.last_request_ns ? (double)(now - vc.last_request_ns) / 1e6 : -1.0,
            vc.actuate_errors);
        for (unsigned i = 0; i < 100; i++) { /* last 100 cycles = 2 s */
            const uint64_t idx = (vc.cycles + LF_LAT_RECENT - 99 + i) % LF_LAT_RECENT;
            ADD("%s%u", i ? "," : "", atomic_load(&((struct lf_shm_vctl *)c)->recent_us[idx]));
        }
        ADD("]}");
    }
    if (fp) {
        struct lf_shm_frames *f = (struct lf_shm_frames *)fp;
        ADD(",\"cam\":{\"connected\":%u,\"fps\":%.1f,\"errors\":%u,\"published\":%llu}", atomic_load(&f->connected),
            atomic_load(&f->fps_x100) / 100.0, atomic_load(&f->rx_errors),
            (unsigned long long)atomic_load(&f->published));
    }
    ADD("}");
#undef ADD
    return n < cap ? n : cap - 1;
}

int main(int argc, char **argv)
{
    const char *conf_path = lf_conf_default_path();
    int prio = LF_PRIO_BRIDGE, opt;
    while ((opt = getopt(argc, argv, "c:w:P:")) != -1) {
        switch (opt) {
        case 'c': conf_path = optarg; break;
        case 'w': g_web = optarg; break;
        case 'P': prio = atoi(optarg); break;
        default:
            fprintf(stderr, "usage: %s [-c conf] [-w web_dir] [-P prio]\n", argv[0]);
            return 2;
        }
    }
    lf_log_init("bridge", 0);
    char err[256];
    if (lf_conf_load(conf_path, &g_conf, err, sizeof err) != 0) {
        LF_ERR("config: %s", err);
        return 1;
    }
    int rc = lf_set_fifo(prio);
    if (rc) LF_WARN("SCHED_FIFO %d: %s", prio, strerror(rc));
    if (lf_proc_announce("bridge") != 0) LF_WARN("announce: %s", strerror(errno));
    for (int i = 0; i < MAX_CLIENTS; i++) g_cl[i].fd = -1;

    int ls = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)g_conf.dashboard_port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (ls < 0 || bind(ls, (struct sockaddr *)&a, sizeof a) != 0 || listen(ls, 8) != 0) {
        LF_ERR("port %d: %s", g_conf.dashboard_port, strerror(errno));
        return 1;
    }
    LF_INFO("dashboard on http://<vm>:%d/ from %s", g_conf.dashboard_port, g_web);

    const void *vp = NULL, *cp = NULL, *fp = NULL;
    int sup_coid = -1;
    uint64_t next_push = lf_now_ns(), next_attach = 0;
    static char json[16384];
    for (;;) {
        const uint64_t now = lf_now_ns();
        if (now >= next_attach) { /* (re)attach to the read-only sources once per second */
            next_attach = now + LF_NS_PER_S;
            if (!vp && lf_shm_open_ro(LF_SHM_VEHICLE, sizeof(struct lf_shm_vehicle), &vp) != 0) vp = NULL;
            if (!cp && lf_shm_open_ro(LF_SHM_VCTL, sizeof(struct lf_shm_vctl), &cp) != 0) cp = NULL;
            if (!fp && lf_shm_open_ro(LF_SHM_FRAMES, sizeof(struct lf_shm_frames), &fp) != 0) fp = NULL;
            g_frames = fp;
            for (unsigned i = 0; i < N_PROCS; i++)
                if (!g_procs[i]) {
                    char path[64];
                    snprintf(path, sizeof path, "%s%s", LF_SHM_PROC_PREFIX, g_proc_names[i]);
                    if (lf_shm_open_ro(path, sizeof(struct lf_shm_proc), &g_procs[i]) != 0) g_procs[i] = NULL;
                }
            if (sup_coid == -1) sup_coid = name_open(LF_NAME_SUP, 0);
        }
        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(ls, &rd);
        int maxfd = ls;
        for (int i = 0; i < MAX_CLIENTS; i++)
            if (g_cl[i].fd >= 0) {
                FD_SET(g_cl[i].fd, &rd);
                if (g_cl[i].fd > maxfd) maxfd = g_cl[i].fd;
            }
        const uint64_t wait = next_push > now ? next_push - now : 0;
        struct timeval tv = { (time_t)(wait / LF_NS_PER_S), (long)((wait % LF_NS_PER_S) / 1000) };
        int nready = select(maxfd + 1, &rd, NULL, NULL, &tv);
        if (nready > 0 && FD_ISSET(ls, &rd)) {
            int fd = accept(ls, NULL, NULL);
            if (fd >= 0) {
                int slot = -1;
                for (int i = 0; i < MAX_CLIENTS && slot < 0; i++)
                    if (g_cl[i].fd < 0) slot = i;
                if (slot < 0) {
                    close(fd);
                } else {
                    struct timeval st = { 0, 50000 }; /* a slow browser must not stall the bridge */
                    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &st, sizeof st);
                    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
                    g_cl[slot].fd = fd;
                    g_cl[slot].ws = 0;
                    g_cl[slot].have = 0;
                }
            }
        }
        for (int i = 0; nready > 0 && i < MAX_CLIENTS; i++) {
            struct client *c = &g_cl[i];
            if (c->fd < 0 || !FD_ISSET(c->fd, &rd)) continue;
            if (c->ws) { /* read and discard: the dashboard cannot command anything */
                char junk[512];
                if (recv(c->fd, junk, sizeof junk, 0) <= 0) drop(c);
                continue;
            }
            ssize_t r = recv(c->fd, c->req + c->have, sizeof c->req - 1 - c->have, 0);
            if (r <= 0) {
                drop(c);
                continue;
            }
            c->have += (size_t)r;
            c->req[c->have] = '\0';
            handle_request(c);
        }
        if (lf_now_ns() >= next_push) {
            next_push += PUSH_NS;
            if (next_push < lf_now_ns()) next_push = lf_now_ns() + PUSH_NS;
            int any = 0;
            for (int i = 0; i < MAX_CLIENTS; i++) any |= g_cl[i].fd >= 0 && g_cl[i].ws;
            if (!any) continue;
            const size_t n = build_json(json, sizeof json, sup_coid, vp, cp, fp);
            if (sup_coid != -1 && strstr(json, "\"sup\":false")) {
                name_close(sup_coid); /* supervisor restarted or busy: reconnect next second */
                sup_coid = -1;
            }
            uint8_t h[10];
            const size_t hl = lf_ws_text_header(n, h);
            for (int i = 0; i < MAX_CLIENTS; i++) {
                struct client *c = &g_cl[i];
                if (c->fd < 0 || !c->ws) continue;
                if (send_all(c->fd, h, hl) != 0 || send_all(c->fd, json, n) != 0) drop(c);
            }
        }
    }
}
